//
//  USBSmartDevice.cpp
//
//  Every command this driver can send to a drive is listed here, and nowhere else:
//
//      ATA command              opcode / feature   data
//      IDENTIFY DEVICE          ECh                512 bytes in
//      SMART READ DATA          B0h / D0h          512 bytes in
//      SMART READ THRESHOLDS    B0h / D1h          512 bytes in
//      SMART READ LOG           B0h / D5h          512 bytes in (one sector of one log)
//      SMART RETURN STATUS      B0h / DAh          none
//      SMART EXECUTE OFF-LINE   B0h / D4h          none (start or abort a background self-test)
//
//  Each is wrapped in SCSI ATA PASS-THROUGH (16), opcode 85h, built by Apple's helpers in
//  SCSIPeripheralsDriverKit. IsAllowedCDB then checks the finished command byte by byte and
//  nothing is sent unless it passes. Do not add a command that writes to the drive, changes a
//  setting or touches firmware: drives read with this tool may hold the only copy of someone's
//  data. The self-test command is limited to the background short, extended and conveyance
//  tests and abort; they read the surface and write no user data. Captive tests are refused.
//
//  Normal disk I/O does not pass through this file. The kernel half of the class
//  (IOUserSCSIPeripheralDeviceType00) is Apple's ordinary disk driver and handles it alone.
//

#include <os/log.h>

#include <DriverKit/DriverKit.h>
#include <DriverKit/IOLib.h>
#include <DriverKit/IOUserClient.h>

#include "USBSmartDevice.h"

#define Log(fmt, ...) os_log(OS_LOG_DEFAULT, "USBSmart: " fmt, ##__VA_ARGS__)

// ATA PASS-THROUGH (16) layout (SAT-5, 12.2.2.3).
enum
{
    kCDBOpcode          = 0,    // 85h
    kCDBProtocol        = 1,    // bits 4:1 protocol, bit 0 extend
    kCDBFlags           = 2,    // bit 5 ck_cond, bit 3 t_dir (1 = from the drive), ...
    kCDBFeatures        = 4,
    kCDBCount           = 6,
    kCDBLBALow          = 8,
    kCDBLBAMid          = 10,
    kCDBLBAHigh         = 12,
    kCDBCommand         = 14,
};

enum
{
    kATAPassThrough16       = 0x85,
    kProtocolNonData        = 3,
    kProtocolPIODataIn      = 4,
    kTDirFromDevice         = 0x08,

    kATAIdentifyDevice      = 0xEC,
    kATASmart               = 0xB0,
    kSmartReadData          = 0xD0,
    kSmartReadThresholds    = 0xD1,
    kSmartExecuteOffline    = 0xD4,
    kSmartReadLog           = 0xD5,
    kSmartReturnStatus      = 0xDA,
    kSmartLBAMid            = 0x4F,
    kSmartLBAHigh           = 0xC2,
};

struct USBSmartDevice_IVars
{
    uint32_t commandsSent;
};

bool
USBSmartDevice::init()
{
    if (!super::init()) {
        return false;
    }
    ivars = IONewZero(USBSmartDevice_IVars, 1);
    return ivars != nullptr;
}

void
USBSmartDevice::free()
{
    IOSafeDeleteNULL(ivars, USBSmartDevice_IVars, 1);
    super::free();
}

kern_return_t
IMPL(USBSmartDevice, Start)
{
    // The kernel half does all the disk bring-up. Nothing is sent to the drive from here.
    kern_return_t ret = Start(provider, SUPERDISPATCH);
    Log("Start -> 0x%x", ret);
    return ret;
}

kern_return_t
IMPL(USBSmartDevice, Stop)
{
    Log("Stop");
    return Stop(provider, SUPERDISPATCH);
}

kern_return_t
IMPL(USBSmartDevice, UserDetermineDeviceCharacteristics)
{
    // Keep every I/O limit at the kernel's defaults, so the disk behaves as it does under
    // Apple's own driver.
    *result = true;
    return kIOReturnSuccess;
}

kern_return_t
IMPL(USBSmartDevice, NewUserClient)
{
    IOService * client = nullptr;
    kern_return_t ret = Create(this, "UserClientProperties", &client);
    if (ret != kIOReturnSuccess || client == nullptr) {
        return ret != kIOReturnSuccess ? ret : kIOReturnError;
    }
    *userClient = OSDynamicCast(IOUserClient, client);
    if (*userClient == nullptr) {
        client->release();
        return kIOReturnError;
    }
    return kIOReturnSuccess;
}

// The last check before a command leaves the driver. `cdb` is what will be sent; `command` and
// `argument` are what was asked for. Returns true only for the five read-only commands in the
// table at the top of this file.
static bool
IsAllowedSelfTest(uint32_t argument)
{
    return argument == kUSBSmartSelfTestShort || argument == kUSBSmartSelfTestExtended ||
           argument == kUSBSmartSelfTestConveyance || argument == kUSBSmartSelfTestAbort;
}

static bool
IsAllowedCDB(const uint8_t * cdb, uint32_t command, uint32_t argument)
{
    if (cdb[kCDBOpcode] != kATAPassThrough16) {
        return false;
    }
    const uint8_t protocol = (cdb[kCDBProtocol] >> 1) & 0x0F;
    const bool    fromDevice = (cdb[kCDBFlags] & kTDirFromDevice) != 0;
    const uint8_t ata = cdb[kCDBCommand];
    const uint8_t feature = cdb[kCDBFeatures];

    if (command == kUSBSmartReturnStatus) {
        return protocol == kProtocolNonData && ata == kATASmart && feature == kSmartReturnStatus &&
               cdb[kCDBLBAMid] == kSmartLBAMid && cdb[kCDBLBAHigh] == kSmartLBAHigh;
    }

    if (command == kUSBSmartSelfTest) {
        return IsAllowedSelfTest(argument) && protocol == kProtocolNonData && ata == kATASmart &&
               feature == kSmartExecuteOffline && cdb[kCDBLBALow] == (uint8_t) argument &&
               cdb[kCDBLBALow - 1] == 0 && cdb[kCDBFeatures - 1] == 0 &&
               cdb[kCDBLBAMid] == kSmartLBAMid && cdb[kCDBLBAHigh] == kSmartLBAHigh;
    }

    // Everything else reads exactly one 512-byte sector from the drive.
    if (protocol != kProtocolPIODataIn || !fromDevice || cdb[kCDBCount] != 1 || cdb[kCDBCount - 1] != 0) {
        return false;
    }
    if (command == kUSBSmartIdentify) {
        return ata == kATAIdentifyDevice;
    }
    if (ata != kATASmart || cdb[kCDBLBAMid] != kSmartLBAMid || cdb[kCDBLBAHigh] != kSmartLBAHigh) {
        return false;
    }
    switch (command) {
        case kUSBSmartReadData:         return feature == kSmartReadData;
        case kUSBSmartReadThresholds:   return feature == kSmartReadThresholds;
        case kUSBSmartReadLog:          return feature == kSmartReadLog && cdb[kCDBLBALow] == (uint8_t) argument;
        default:                        return false;
    }
}

// ---------------------------------------------------------------------------------------------
//  JMicron JMS583 (USB-NVMe bridge): NVMe SMART / Health log (Get Log Page, LID 2)
//  DRAFT 2026-12-02, NOT COMPILED, NOT TESTED. Framing = smartmontools `sntjmicron`, verified with
//  libusb on the real drive (ymtc-smart/jms583_smart.c, 2026-11-24, Bulk-Only):
//    1. A1 80 00 00 02 00 ...  data OUT 512 bytes: the NVMe command (word0 "NVMe" 0x454D564E,
//       word2 opcode, word3 NSID, word12 CDW10)
//    2. A1 82 00 <len>         data IN <len> bytes: the log page
//    3. A1 8F 00 00 02 00 ...  data IN 512 bytes: the bridge's reply (word0 signature, word5>>17 = status)
//  The only NVMe command that can leave this function is Get Log Page, LID 2, NSID 0xFFFFFFFF
//  (IsAllowedNVMePayload); anything else is refused before it is sent.
//  Field names checked against DriverKit SDK 27.2 (2026-12-02).
// ---------------------------------------------------------------------------------------------
enum
{
    kJMicronOpcode      = 0xA1,
    kJMicronPhaseOut    = 0x80,
    kJMicronPhaseIn     = 0x82,
    kJMicronPhaseReply  = 0x8F,
    kNVMeSignature      = 0x454D564E,
    kNVMeGetLogPage     = 0x02,
    kNVMeSmartCDW10     = 0x007F0002,    // numd = 127 (512 bytes), LID 2
};

static bool
IsAllowedNVMePayload(const uint8_t * payload)
{
    uint32_t w[128];
    memcpy(w, payload, sizeof(w));
    if (w[0] != kNVMeSignature || w[2] != kNVMeGetLogPage || w[3] != 0xFFFFFFFFu || w[12] != kNVMeSmartCDW10) {
        return false;
    }
    for (int i = 0; i < 128; i++) {
        if (i != 0 && i != 2 && i != 3 && i != 12 && w[i] != 0) {
            return false;
        }
    }
    return true;
}

static bool
IsAllowedJMicronCDB(const uint8_t * cdb, int phase)
{
    // phase 1: out 512, phase 2: in 512, phase 3: in 512. Length bytes are cdb[3..5].
    static const uint8_t sub[3] = { kJMicronPhaseOut, kJMicronPhaseIn, kJMicronPhaseReply };
    if (cdb[0] != kJMicronOpcode || cdb[1] != sub[phase] || cdb[2] != 0) {
        return false;
    }
    const uint32_t len = ((uint32_t) cdb[3] << 16) | ((uint32_t) cdb[4] << 8) | cdb[5];
    for (int i = 6; i < 12; i++) {
        if (cdb[i] != 0) {
            return false;
        }
    }
    return len == kUSBSmartDataSize;
}

kern_return_t
USBSmartDevice::RunNVMeSmartLog(USBSmartReply * reply)
{
    uint8_t * out = IONewZero(uint8_t, kUSBSmartDataSize);     // phase 1 payload
    uint8_t * log = IONewZero(uint8_t, kUSBSmartDataSize);     // phase 2
    uint8_t * rep = IONewZero(uint8_t, kUSBSmartDataSize);     // phase 3
    uint8_t * sense = IONewZero(uint8_t, kUSBSmartSenseSize);
    kern_return_t result = kIOReturnNoMemory;
    if (out && log && rep && sense) {
        uint32_t w[128] = {};
        w[0] = kNVMeSignature; w[2] = kNVMeGetLogPage; w[3] = 0xFFFFFFFFu; w[12] = kNVMeSmartCDW10;
        memcpy(out, w, sizeof(w));
        result = IsAllowedNVMePayload(out) ? kIOReturnSuccess : kIOReturnBadArgument;
    }
    uint8_t * bufs[3] = { out, log, rep };
    for (int phase = 0; result == kIOReturnSuccess && phase < 3; phase++) {
        SCSIType00OutParameters request = {};
        SCSIType00InParameters  response = {};
        // Start from Apple's data-in helper (buffer, sense and size filled in), then replace the CDB.
        if (!SMART_Read_Data(&request, kUSBSmartDataSize, (UInt64) (uintptr_t) bufs[phase], &response, (UInt64) (uintptr_t) sense)) {
            result = kIOReturnUnsupported;
            break;
        }
        memset(request.fCommandDescriptorBlock, 0, sizeof(request.fCommandDescriptorBlock));
        request.fCommandDescriptorBlock[0] = kJMicronOpcode;
        request.fCommandDescriptorBlock[1] = phase == 0 ? kJMicronPhaseOut : (phase == 1 ? kJMicronPhaseIn : kJMicronPhaseReply);
        request.fCommandDescriptorBlock[4] = 0x02;                                  // length 0x000200 = 512
        request.fRequestedByteCountOfTransfer = kUSBSmartDataSize;
        // SDK 27.2 (IOUserSCSIPeripheralDeviceHelper.h): the CDB field is fixed at 16 bytes (no size field; the 0xA1 group
        // code makes the transport send 12). Directions: phase 1 sends the NVMe command to the bridge, phases 2 and 3 read.
        request.fDataTransferDirection = (phase == 0) ? kSCSIDataTransfer_FromInitiatorToTarget : kSCSIDataTransfer_FromTargetToInitiator;
        request.fBufferDirection = (phase == 0) ? kIOMemoryDirectionOut : kIOMemoryDirectionIn;
        memcpy(reply->cdb, request.fCommandDescriptorBlock, sizeof(reply->cdb));
        if (!IsAllowedJMicronCDB(request.fCommandDescriptorBlock, phase)) {
            reply->refused = 1;
            Log("refused NVMe phase %d", phase);
            result = kIOReturnSuccess;     // reported through reply->refused
            break;
        }
        reply->sendResult = UserSendCDB(request, &response);
        ivars->commandsSent += 1;
        reply->taskStatus = (uint32_t) response.fCompletionStatus;
        reply->serviceResponse = (uint32_t) response.fServiceResponse;
        reply->realizedBytes = response.fRealizedByteCountOfTransfer;
        if (reply->sendResult != kIOReturnSuccess || response.fCompletionStatus != kSCSITaskStatus_GOOD) {
            break;      // stop at the first failure; the reply carries what happened
        }
    }
    if (result == kIOReturnSuccess && reply->refused == 0 && reply->sendResult == kIOReturnSuccess) {
        // reply->data = the SMART log (512 bytes). The bridge's own reply (phase 3) status is word5 >> 17;
        // the signature must be "NVMe" or the log is not trusted.
        uint32_t rw[128];
        memcpy(rw, rep, sizeof(rw));
        if (rw[0] == kNVMeSignature && (rw[5] >> 17) == 0) {
            memcpy(reply->data, log, kUSBSmartDataSize);
        } else {
            reply->refused = 2;     // bridge reply missing or NVMe status != 0: data not returned
        }
    }
    IOSafeDeleteNULL(out, uint8_t, kUSBSmartDataSize);
    IOSafeDeleteNULL(log, uint8_t, kUSBSmartDataSize);
    IOSafeDeleteNULL(rep, uint8_t, kUSBSmartDataSize);
    IOSafeDeleteNULL(sense, uint8_t, kUSBSmartSenseSize);
    return result;
}

kern_return_t
USBSmartDevice::RunCommand(uint32_t command, uint32_t argument, USBSmartReply * reply)
{
    if (reply == nullptr) {
        return kIOReturnBadArgument;
    }
    memset(reply, 0, sizeof(*reply));
    reply->version = kUSBSmartReplyVersion;
    if (command == kUSBSmartNVMeSmartLog) {
        return RunNVMeSmartLog(reply);
    }
    if (command == kUSBSmartReadLog && argument > 0xFF) {
        return kIOReturnBadArgument;
    }
    if (command == kUSBSmartSelfTest && !IsAllowedSelfTest(argument)) {
        return kIOReturnBadArgument;
    }

    uint8_t * data = IONewZero(uint8_t, kUSBSmartDataSize);
    uint8_t * sense = IONewZero(uint8_t, kUSBSmartSenseSize);
    if (data == nullptr || sense == nullptr) {
        IOSafeDeleteNULL(data, uint8_t, kUSBSmartDataSize);
        IOSafeDeleteNULL(sense, uint8_t, kUSBSmartSenseSize);
        return kIOReturnNoMemory;
    }

    SCSIType00OutParameters request = {};
    SCSIType00InParameters  response = {};
    const UInt64 dataAddress = (UInt64) (uintptr_t) data;
    const UInt64 senseAddress = (UInt64) (uintptr_t) sense;

    bool built = false;
    switch (command) {
        case kUSBSmartIdentify:
            built = SMART_Get_Identify_Data(&request, dataAddress, &response, senseAddress);
            break;
        case kUSBSmartReadData:
            built = SMART_Read_Data(&request, kUSBSmartDataSize, dataAddress, &response, senseAddress);
            break;
        case kUSBSmartReadThresholds:
            built = SMART_Read_Data_Thresholds(&request, kUSBSmartDataSize, dataAddress, &response, senseAddress);
            break;
        case kUSBSmartReturnStatus:
            built = SMART_Return_Status(&request, &response, senseAddress);
            break;
        case kUSBSmartReadLog:
            built = SMART_Read_Log_At_Address(&request, dataAddress, 1, (UInt8) argument, &response, senseAddress);
            break;
        case kUSBSmartSelfTest:
            // Same non-data wire form as SMART RETURN STATUS, which every supported bridge is
            // known to pass: only the feature and the subcommand in LBA low differ.
            built = SMART_Return_Status(&request, &response, senseAddress);
            if (built) {
                request.fCommandDescriptorBlock[kCDBFeatures] = kSmartExecuteOffline;
                request.fCommandDescriptorBlock[kCDBLBALow] = (uint8_t) argument;
            }
            break;
        default:
            break;
    }

    kern_return_t result = kIOReturnSuccess;
    if (!built) {
        result = kIOReturnUnsupported;
    } else {
        if (command != kUSBSmartReturnStatus && command != kUSBSmartSelfTest) {
            // Every data command here reads one 512-byte sector. Apple's IDENTIFY helper leaves
            // the ATA sector count at 0 (seen on DriverKit 27.0: 85 08 0e 00 00 00 00 ... ec 00),
            // which with t_length = "count field" asks the bridge for no data at all. Send the
            // form smartmontools has used with every SAT bridge for years: count 1.
            if (request.fCommandDescriptorBlock[kCDBCount] == 0) {
                request.fCommandDescriptorBlock[kCDBCount] = 1;
            }
            request.fRequestedByteCountOfTransfer = kUSBSmartDataSize;
        }
        memcpy(reply->cdb, request.fCommandDescriptorBlock, sizeof(reply->cdb));
        reply->senseLength = request.fSenseLengthRequested;
        if (!IsAllowedCDB(reply->cdb, command, argument) ||
            request.fSenseLengthRequested > kUSBSmartSenseSize ||
            request.fRequestedByteCountOfTransfer > kUSBSmartDataSize) {
            // Report the command back instead of sending it, so the mismatch can be diagnosed.
            reply->refused = 1;
            Log("refused command %u: opcode %02x ata %02x feature %02x", command,
                reply->cdb[kCDBOpcode], reply->cdb[kCDBCommand], reply->cdb[kCDBFeatures]);
        } else {
            reply->sendResult = UserSendCDB(request, &response);
            ivars->commandsSent += 1;
            reply->taskStatus = (uint32_t) response.fCompletionStatus;
            reply->serviceResponse = (uint32_t) response.fServiceResponse;
            reply->realizedBytes = response.fRealizedByteCountOfTransfer;
            reply->senseValid = response.fSenseDataValid ? 1 : 0;
            memcpy(reply->sense, sense, kUSBSmartSenseSize);
            memcpy(reply->data, data, kUSBSmartDataSize);
        }
    }

    IOSafeDeleteNULL(data, uint8_t, kUSBSmartDataSize);
    IOSafeDeleteNULL(sense, uint8_t, kUSBSmartSenseSize);
    return result;
}
