//
//  NVMe.swift  (fork patch 2026-12-02, DRAFT, not compiled)
//
//  `usbsmart <disk> --nvme`: asks the driver for the NVMe SMART / Health log (command 6) and prints it.
//  Field offsets: NVMe base spec, Get Log Page 02h (the same offsets as ymtc-smart/jms583_smart.c).
//

import Foundation

private func le64(_ b: [UInt8], _ o: Int) -> UInt64 {
    var v: UInt64 = 0
    for i in 0..<8 { v |= UInt64(b[o + i]) << UInt64(8 * i) }
    return v
}

func runNVMeSmart(_ disk: SmartDisk) -> Int32 {
    do {
        let reply = try disk.run(.nvmeSmartLog)
        guard reply.succeeded else {
            print("NVMe SMART failed: " + reply.failure)
            return 3
        }
        let d = reply.data
        let kelvin = Int(d[1]) | Int(d[2]) << 8
        print("NVMe SMART / Health (JMicron bridge, read while mounted)")
        print(String(format: "  critical warning     0x%02x", d[0]))
        print("  temperature          \(kelvin - 273) C")
        print("  available spare      \(d[3]) % (threshold \(d[4]) %)")
        print("  percentage used      \(d[5]) %")
        print("  data units written   \(le64(d, 48)) (x 512000 bytes = \(Double(le64(d, 48)) * 512000 / 1e12) TB)")
        print("  power on hours       \(le64(d, 128))")
        print("  unsafe shutdowns     \(le64(d, 144))")
        print("  media errors         \(le64(d, 160))")
        return d[0] != 0 ? 4 : 0
    } catch {
        print("\(error)")
        return 3
    }
}
