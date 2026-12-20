import Foundation
import Darwin
import IOKit.ps
import SystemConfiguration

/// A missing measurement is distinct from a real zero (for example, the first network sample).
struct MacMetrics {
    var user = -1, system = -1, memoryMiB = -1, totalMiB = -1, pressure = -1, swapMiB = -1
    var download = -1, upload = -1, diskFreeGiB = -1, diskGiB = -1
    var battery = -1, external = -1, thermal = -1
    var cpu: Int { user < 0 ? -1 : user + system }
}

/// Single-owner sampler. Reads counters directly rather than launching processes.
final class MacSampler {
    typealias CPU = (user: UInt32, system: UInt32, idle: UInt32, nice: UInt32)
    struct Traffic {
        let device: String, input: UInt64, output: UInt64, time: Double
    }
    private var ticks: CPU?
    private var net: Traffic?
    private var measures = MacMetrics()
    private let host = mach_host_self()
    deinit { mach_port_deallocate(mach_task_self_,host) }
    private var lastMemory = -100.0, lastPower = -100.0, lastStorage = -100.0
    private var lastSample = -100.0

    static func usage(_ start: CPU, _ end: CPU) -> (Int, Int) {
        let user = UInt64(end.user &- start.user) + UInt64(end.nice &- start.nice)
        let system = UInt64(end.system &- start.system), idle = UInt64(end.idle &- start.idle)
        let total = user + system + idle
        guard total > 0 else { return (-1,-1) }
        let used = Int(((user + system) * 100 + total/2) / total)
        let sys = Int((system * 100 + total/2) / total)
        return (used - sys, sys)
    }

    static func rates(_ a: Traffic, _ b: Traffic) -> (Int,Int) {
        let dt = b.time - a.time
        guard b.device == a.device, dt >= 0.08, dt < 4, b.input >= a.input, b.output >= a.output else { return (-1,-1) }
        func rate(_ n: UInt64) -> Int { Int(min(Double(Int32.max), (Double(n) / dt).rounded())) }
        return (rate(b.input - a.input), rate(b.output - a.output))
    }

    private func cpuCounters() -> CPU? {
        var raw = host_cpu_load_info_data_t()
        var count = mach_msg_type_number_t(MemoryLayout.size(ofValue: raw) / 4)
        let result = withUnsafeMutablePointer(to: &raw) {
            $0.withMemoryRebound(to: integer_t.self, capacity: Int(count)) {
                host_statistics(host, HOST_CPU_LOAD_INFO, $0, &count)
            }
        }
        return result == KERN_SUCCESS ? raw.cpu_ticks : nil
    }

    private func sampleMemory() {
        let total = Int(ProcessInfo.processInfo.physicalMemory / 1048576)
        measures.totalMiB = total > 0 ? total : -1
        var raw = vm_statistics64_data_t()
        var count = mach_msg_type_number_t(MemoryLayout.size(ofValue: raw) / 4)
        let result = withUnsafeMutablePointer(to: &raw) {
            $0.withMemoryRebound(to: integer_t.self, capacity: Int(count)) {
                host_statistics64(host, HOST_VM_INFO64, $0, &count)
            }
        }
        // Physical, non-purgeable anonymous pages, including compressed pages in RAM and wired memory.
        let pages = max(0, Int(raw.internal_page_count) - Int(raw.purgeable_count))
                  + Int(raw.wire_count) + Int(raw.compressor_page_count)
        measures.memoryMiB = result == KERN_SUCCESS && total > 0 ? min(total, pages * Int(vm_kernel_page_size) / 1048576) : -1
        var swap = xsw_usage()
        var n = MemoryLayout.size(ofValue: swap)
        measures.swapMiB = sysctlbyname("vm.swapusage", &swap, &n, nil, 0) == 0 ? Int(swap.xsu_used / 1048576) : -1
        var p: Int32 = 0
        n = MemoryLayout.size(ofValue: p)
        if sysctlbyname("kern.memorystatus_vm_pressure_level", &p, &n, nil, 0) == 0 {
            measures.pressure = p == 1 ? 0 : p == 2 ? 1 : p == 4 ? 2 : -1
        } else { measures.pressure = -1 }
    }

    private func traffic(_ now: Double) -> Traffic? {
        // One primary interface. Do not double count tunneled and physical interfaces.
        let family = ["IPv4","IPv6"]
        var name: String?
        for f in family {
            if let d = SCDynamicStoreCopyValue(nil, "State:/Network/Global/\(f)" as CFString) as? [String:Any],
               let primary = d["PrimaryInterface"] as? String { name = primary; break }
        }
        var head: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&head) == 0, let head = head else { return nil }
        defer { freeifaddrs(head) }
        var it: UnsafeMutablePointer<ifaddrs>? = head
        var fallback: Traffic?
        while let p = it {
            let row = p.pointee
            it = row.ifa_next
            guard let address = row.ifa_addr, address.pointee.sa_family == UInt8(AF_LINK),
                  row.ifa_flags & UInt32(IFF_UP | IFF_RUNNING) == UInt32(IFF_UP | IFF_RUNNING),
                  let ptr = row.ifa_data else { continue }
            let dev = String(cString: row.ifa_name)
            let info = ptr.assumingMemoryBound(to: if_data.self).pointee
            let counters = Traffic(device: dev, input: UInt64(info.ifi_ibytes), output: UInt64(info.ifi_obytes), time: now)
            if dev == name { return counters }
            if dev.hasPrefix("en"), fallback == nil { fallback = counters }
        }
        return fallback
    }

    private func samplePower() {
        measures.thermal = Int(ProcessInfo.processInfo.thermalState.rawValue)
        measures.battery = -1
        measures.external = -1
        guard let blob = IOPSCopyPowerSourcesInfo()?.takeRetainedValue() else { return }
        if let kind = IOPSGetProvidingPowerSourceType(blob)?.takeUnretainedValue() as String? {
            measures.external = kind == kIOPSACPowerValue ? 1 : kind == kIOPSBatteryPowerValue ? 0 : -1
        }
        guard let sources = IOPSCopyPowerSourcesList(blob)?.takeRetainedValue() as? [CFTypeRef] else { return }
        for source in sources {
            guard let d = IOPSGetPowerSourceDescription(blob, source)?.takeUnretainedValue() as? [String: Any],
                  d[kIOPSTypeKey] as? String == kIOPSInternalBatteryType,
                  let value = d[kIOPSCurrentCapacityKey] as? Int,
                  let maxValue = d[kIOPSMaxCapacityKey] as? Int, maxValue > 0 else { continue }
            measures.battery = min(100,max(0,value*100 / maxValue))
            return
        }
    }

    private func sampleDisk() {
        let url = URL(fileURLWithPath: "/")
        let d = try? url.resourceValues(forKeys:[.volumeTotalCapacityKey,.volumeAvailableCapacityKey])
        measures.diskFreeGiB = d?.volumeAvailableCapacity.map{$0 / 1_073_741_824} ?? -1
        measures.diskGiB = d?.volumeTotalCapacity.map{$0 / 1_073_741_824} ?? -1
    }

    func reset() { ticks = nil; net = nil; lastSample = -100 }
    func sample(now: Double = ProcessInfo.processInfo.systemUptime) -> MacMetrics {
        let gap = now - lastSample
        if gap >= 0 && gap < 0.4 { return measures }
        if gap > 3 || gap < 0 { ticks = nil; net = nil }
        let cpu = cpuCounters(), counter = traffic(now)
        if let a = ticks, let b = cpu { (measures.user, measures.system) = Self.usage(a,b) }
        else { measures.user = -1; measures.system = -1 }
        if let a = net, let b = counter { (measures.download,measures.upload) = Self.rates(a,b) }
        else { measures.download = -1; measures.upload = -1 }
        ticks = cpu
        net = counter
        if now - lastMemory >= 1.85 || gap > 3 { sampleMemory(); lastMemory = now }
        if now - lastStorage >= 59.5 || gap > 3 { sampleDisk(); lastStorage = now }
        if now - lastPower >= 4.8 || gap > 3 { samplePower(); lastPower = now }
        lastSample = now
        return measures
    }
}
