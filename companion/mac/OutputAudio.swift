import AudioToolbox

/// Query the current device for each action. Headphones and HDMI can change without a relaunch.
struct OutputAudio {
    private let id:AudioDeviceID
    init?() {
        var a=AudioObjectPropertyAddress(mSelector:kAudioHardwarePropertyDefaultOutputDevice,mScope:kAudioObjectPropertyScopeGlobal,mElement:kAudioObjectPropertyElementMain)
        var output=AudioDeviceID(kAudioObjectUnknown), bytes=UInt32(MemoryLayout<AudioDeviceID>.size)
        guard AudioObjectGetPropertyData(AudioObjectID(kAudioObjectSystemObject),&a,0,nil,&bytes,&output)==noErr,
              output != kAudioObjectUnknown else {return nil}
        id=output
    }
    private func address(_ selector:AudioObjectPropertySelector)->AudioObjectPropertyAddress {
        AudioObjectPropertyAddress(mSelector:selector,mScope:kAudioDevicePropertyScopeOutput,mElement:kAudioObjectPropertyElementMain)
    }
    var percent:Int? {
        var v=Float32(0),n=UInt32(MemoryLayout<Float32>.size)
        var a=address(kAudioHardwareServiceDeviceProperty_VirtualMainVolume)
        if AudioObjectGetPropertyData(id,&a,0,nil,&n,&v) != noErr {
            a=address(kAudioDevicePropertyVolumeScalar)
            guard AudioObjectGetPropertyData(id,&a,0,nil,&n,&v)==noErr else {return nil}
        }
        guard v.isFinite,(0...1).contains(v) else {return nil}
        return Int((v*100).rounded())
    }
    var muted:Bool? {
        var v=UInt32(0),n=UInt32(MemoryLayout<UInt32>.size)
        var a=address(kAudioDevicePropertyMute)
        guard AudioObjectGetPropertyData(id,&a,0,nil,&n,&v)==noErr else {return nil}
        return v != 0
    }
    func setVolume(_ level:Int)->CommandStatus {
        guard (0...100).contains(level) else {return .failed}
        var v=Float32(level)/100
        for selector in [kAudioHardwareServiceDeviceProperty_VirtualMainVolume,kAudioDevicePropertyVolumeScalar] {
            var a=address(selector),ok=DarwinBoolean(false)
            if AudioObjectIsPropertySettable(id,&a,&ok)==noErr,ok.boolValue {
                return AudioObjectSetPropertyData(id,&a,0,nil,UInt32(MemoryLayout<Float32>.size),&v)==noErr ? .ok:.failed
            }
        }
        return .unavailable
    }
    func toggleMute()->CommandStatus {
        guard let wasMuted=muted else {return .unavailable}
        var a=address(kAudioDevicePropertyMute),v:UInt32=wasMuted ? 0:1
        return AudioObjectSetPropertyData(id,&a,0,nil,UInt32(MemoryLayout<UInt32>.size),&v)==noErr ? .ok:.failed
    }
}
