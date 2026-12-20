import Foundation
import Darwin
import IOKit
import CryptoKit

struct LinkFailure: LocalizedError {
    let message: String
    init(_ s: String) { message = s }
    var errorDescription: String? { message }
}

extension Data {
    var hex: String {
        let alphabet = Array("0123456789abcdef".utf8)
        var result = [UInt8]()
        result.reserveCapacity(count * 2)
        for byte in self { result += [alphabet[Int(byte >> 4)], alphabet[Int(byte & 15)]] }
        return String(decoding:result,as:UTF8.self)
    }
}

/// The pairing record is never copied into an application bundle or a log.
struct PairStore {
    let folder: URL
    private var url: URL { folder.appendingPathComponent("pair.bin") }
    init(path: String? = nil) {
        if let path = path { folder = URL(fileURLWithPath:path,isDirectory:true) }
        else { folder = FileManager.default.urls(for:.applicationSupportDirectory,in:.userDomainMask)[0].appendingPathComponent("QiguangLink",isDirectory:true) }
    }
    func read() -> SymmetricKey? {
        var info = stat()
        guard lstat(url.path,&info) == 0, info.st_uid == getuid(), info.st_mode & S_IFMT == S_IFREG,
              info.st_mode & 0o077 == 0, info.st_size == 32,
              let data = try? Data(contentsOf:url), data.count == 32 else { return nil }
        return SymmetricKey(data:data)
    }
    func write(_ key: SymmetricKey) throws {
        try FileManager.default.createDirectory(at:folder,withIntermediateDirectories:true,attributes:[.posixPermissions:0o700])
        var info = stat()
        guard lstat(folder.path,&info) == 0, info.st_mode & S_IFMT == S_IFDIR, info.st_uid == getuid(),
              info.st_mode & 0o022 == 0 else { throw LinkFailure("请选用当前账户的私有目录") }
        let tmp = folder.appendingPathComponent(UUID().uuidString)
        let fd = open(tmp.path,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0o600)
        guard fd >= 0 else { throw LinkFailure("无法写入配对记录") }
        defer { Darwin.close(fd); unlink(tmp.path) }
        let count = key.withUnsafeBytes { Darwin.write(fd,$0.baseAddress,$0.count) }
        guard count == 32, fsync(fd) == 0, rename(tmp.path,url.path) == 0 else {throw LinkFailure("配对记录未保存")}
    }
    func remove() throws {
        if unlink(url.path) != 0 && errno != ENOENT { throw LinkFailure("无法移除配对记录") }
    }
}

struct PacketCodec {
    static func tag(_ sid: String, _ key: SymmetricKey) -> String {
        Data(HMAC<SHA256>.authenticationCode(for:Data(sid.utf8),using:key).prefix(8)).hex
    }
    static func encode(sid: String, seq: UInt64, fields: [Int], key: SymmetricKey) throws -> Data {
        guard fields.count == 45, sid.utf8.count == 16 else {throw LinkFailure("数据格式无效")}
        let numbers = fields.map { String(UInt32(exactly:$0) ?? UInt32.max) }.joined(separator:" ")
        let d = Data("D \(sid) \(seq) \(numbers)".utf8)
        guard let combined = try AES.GCM.seal(d,using:key).combined, combined.count < 497 else {throw LinkFailure("数据帧过长")}
        return Data("QGD1 \(combined.hex)\n".utf8)
    }
}

enum Transport: String { case usb = "USB", wifi = "Wi-Fi" }

/// Only the ESP USB Serial/JTAG function. Don't open arbitrary USB modems during discovery.
func espPorts() -> [String] {
    var handles: io_iterator_t = 0
    guard IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOSerialBSDClient"), &handles) == KERN_SUCCESS else {return []}
    defer { IOObjectRelease(handles) }
    var paths: [String] = []
    while true {
        let service = IOIteratorNext(handles)
        guard service != 0 else {break}
        defer { IOObjectRelease(service) }
        func ancestor(_ key:String) -> Int? {
            IORegistryEntrySearchCFProperty(service, kIOServicePlane,key as CFString,kCFAllocatorDefault,IOOptionBits(kIORegistryIterateRecursively|kIORegistryIterateParents)) as? Int
        }
        guard let path = IORegistryEntryCreateCFProperty(service,"IOCalloutDevice" as CFString,kCFAllocatorDefault,0)?.takeRetainedValue() as? String,
              path.hasPrefix("/dev/cu.usbmodem"),ancestor("idVendor")==0x303a,ancestor("idProduct")==0x1001 else { continue }
        paths.append(path)
    }
    return paths.sorted()
}

final class Endpoint {
    let kind: Transport
    let destination: String
    private var input = Data()
    private var dropping = false
    private let fd: Int32
    private var reader: DispatchSourceRead?
    var onLine: ((String,String) -> Void)?
    var onError: (() -> Void)?
    static let port: UInt16 = 41015
    static func validIPv4(_ ip:String) -> Bool {
        var address = in_addr()
        return inet_pton(AF_INET,ip,&address)==1 && address.s_addr != 0
    }
    init(_ type:Transport, _ target:String) throws {
        kind=type; destination=target
        if type == .usb {
            #if QG_PTY_TEST
            guard target.hasPrefix("/dev/ttys"), target.dropFirst(9).allSatisfy({$0.isNumber}) else {throw LinkFailure("需要本机伪终端")}
            #else
            guard target.hasPrefix("/dev/cu.usbmodem"), !target.dropFirst(16).contains("/") else {throw LinkFailure("串口名称无效")}
            #endif
            let f = Darwin.open(target, O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC | O_NOFOLLOW)
            guard f >= 0 else {throw LinkFailure("串口不可用（\(errno)）")}
            var term = termios()
            guard flock(f,LOCK_EX | LOCK_NB)==0, tcgetattr(f,&term)==0 else {Darwin.close(f);throw LinkFailure("串口已被占用")}
            cfmakeraw(&term)
            cfsetspeed(&term,speed_t(B115200))
            term.c_cflag &= ~tcflag_t(HUPCL | CRTSCTS)
            term.c_cflag |= tcflag_t(CLOCAL | CREAD)
            // Explicitly deassert both lines in one ioctl, without a DTR/RTS reset sequence.
            var mask = Int32(TIOCM_DTR | TIOCM_RTS)
            _ = ioctl(f, TIOCMBIC, &mask)
            guard tcsetattr(f,TCSANOW,&term)==0 else {Darwin.close(f);throw LinkFailure("串口设置失败")}
            fd=f
        } else {
            guard Self.validIPv4(target) else {throw LinkFailure("请填写有效的 IPv4 地址")}
            let f = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP)
            guard f >= 0 else {throw LinkFailure("局域网不可用")}
            var yes: Int32 = 1
            guard fcntl(f,F_SETFL,O_NONBLOCK)==0, fcntl(f,F_SETFD,FD_CLOEXEC)==0,
                  setsockopt(f,SOL_SOCKET,SO_BROADCAST,&yes,socklen_t(MemoryLayout.size(ofValue:yes)))==0 else {
                Darwin.close(f);throw LinkFailure("局域网设置失败")
            }
            fd=f
        }
        let source = DispatchSource.makeReadSource(fileDescriptor:fd,queue:.main)
        source.setEventHandler { [weak self] in self?.receive() }
        let f = fd
        source.setCancelHandler { Darwin.close(f) }
        reader = source
        source.resume()
    }
    func close() {reader?.cancel();reader=nil;onLine=nil;onError=nil}
    deinit {close()}

    @discardableResult func send(_ data: Data, to ip: String? = nil) -> Bool {
        guard reader != nil else {return false}
        let written: Int
        if kind == .usb {
            written = data.withUnsafeBytes { Darwin.write(fd,$0.baseAddress,$0.count) }
        } else {
            var a=sockaddr_in()
            a.sin_len=UInt8(MemoryLayout<sockaddr_in>.size)
            a.sin_family=sa_family_t(AF_INET)
            a.sin_port=Self.port.bigEndian
            guard inet_pton(AF_INET,ip ?? destination,&a.sin_addr)==1 else {return false}
            written = withUnsafePointer(to:&a) { ptr in
                ptr.withMemoryRebound(to:sockaddr.self,capacity:1) { sa in
                    data.withUnsafeBytes { sendto(fd,$0.baseAddress,$0.count,0,sa,socklen_t(MemoryLayout<sockaddr_in>.size)) }
                }
            }
        }
        return written == data.count
    }

    private func receive() {
        guard reader != nil else {return}
        var buf=[UInt8](repeating:0,count:1200)
        if kind == .usb {
            let n = Darwin.read(fd,&buf,buf.count)
            if n < 0 && (errno == EAGAIN || errno == EINTR) {return}
            guard n>0 else {onError?();return}
            for v in buf.prefix(n) {
                if v==10 {
                    if !dropping && input.starts(with:[81,71]) {
                        onLine?(String(decoding:input,as:UTF8.self),destination)
                    }
                    dropping=false; input.removeAll(keepingCapacity:true)
                } else if v != 13 {
                    if input.count >= 256 {dropping=true}
                    if !dropping {input.append(v)}
                }
            }
        } else {
            var a = sockaddr_in()
            var len = socklen_t(MemoryLayout<sockaddr_in>.size)
            let n = withUnsafeMutablePointer(to:&a) { ptr in
                ptr.withMemoryRebound(to:sockaddr.self,capacity:1) {
                    recvfrom(fd,&buf,buf.count,0,$0,&len)
                }
            }
            guard n>0 && n<=256, a.sin_port == Self.port.bigEndian else {return}
            var addr=[CChar](repeating:0,count:Int(INET_ADDRSTRLEN))
            guard inet_ntop(AF_INET,&a.sin_addr,&addr,socklen_t(addr.count)) != nil else {return}
            let ip = String(cString:addr)
            guard ip==destination || destination=="255.255.255.255" else {return}
            onLine?(String(decoding:buf.prefix(n),as:UTF8.self).trimmingCharacters(in:.newlines),ip)
        }
    }
}
