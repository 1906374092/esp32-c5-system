import Foundation
import CoreGraphics
import ImageIO
import UniformTypeIdentifiers

let folder = URL(fileURLWithPath:CommandLine.arguments[1])
let cs = CGColorSpace(name:CGColorSpace.sRGB)!
func rgb(_ v:UInt32,_ alpha:CGFloat=1) -> CGColor {
    CGColor(colorSpace:cs,components:[CGFloat((v>>16)&255)/255,CGFloat((v>>8)&255)/255,CGFloat(v&255)/255,alpha])!
}
func draw(_ size:Int, to url:URL) {
    let ctx=CGContext(data:nil,width:size,height:size,bitsPerComponent:8,bytesPerRow:0,space:cs,bitmapInfo:CGImageAlphaInfo.premultipliedLast.rawValue)!
    let s=CGFloat(size)/1024
    ctx.scaleBy(x:s,y:s)
    func rounded(_ x:CGFloat,_ y:CGFloat,_ width:CGFloat,_ height:CGFloat,_ r:CGFloat){
        ctx.addPath(CGPath(roundedRect:CGRect(x:x,y:y,width:width,height:height),cornerWidth:r,cornerHeight:r,transform:nil))
    }
    func blend(_ colors:[UInt32],_ a:CGPoint,_ b:CGPoint){
        let g=CGGradient(colorsSpace:cs,colors:colors.map{rgb($0)} as CFArray,locations:nil)!
        ctx.drawLinearGradient(g,start:a,end:b,options:[.drawsAfterEndLocation,.drawsBeforeStartLocation])
    }
    ctx.saveGState()
    ctx.setShadow(offset:CGSize(width:0,height:-15*s),blur:24*s,color:rgb(0x091b4f,0.26))
    rounded(96,96,832,832,188);ctx.setFillColor(rgb(0x1c3c9c));ctx.fillPath()
    ctx.restoreGState()
    rounded(96,96,832,832,188);ctx.clip()
    blend([0x162655,0x345ad1,0x41c0ed],CGPoint(x:695,y:65),CGPoint(x:320,y:940))
    rounded(207,323,610,438,78);ctx.setFillColor(rgb(0xffffff,0.98));ctx.fillPath()
    rounded(249,369,526,347,41);ctx.saveGState();ctx.clip()
    blend([0x0b2d64,0x246bc4],CGPoint(x:550,y:380),CGPoint(x:395,y:700))
    ctx.setFillColor(rgb(0xffe59b));ctx.fillEllipse(in:CGRect(x:535,y:465,width:176,height:176))
    ctx.beginPath()
    for (x,y) in [(216,520),(328,584),(433,504),(509,548),(628,461),(783,545),(805,333),(215,333)] {
        let p=CGPoint(x:x,y:y)
        if x==216 {ctx.move(to:p)}else {ctx.addLine(to:p)}
    }
    ctx.closePath();ctx.setFillColor(rgb(0x75f0ce));ctx.fillPath()
    ctx.beginPath();ctx.move(to:CGPoint(x:225,y:453));ctx.addCurve(to:CGPoint(x:812,y:479),control1:CGPoint(x:425,y:354),control2:CGPoint(x:624,y:533))
    ctx.addLine(to:CGPoint(x:795,y:340));ctx.addLine(to:CGPoint(x:213,y:340));ctx.closePath();ctx.setFillColor(rgb(0x1fa7c3));ctx.fillPath()
    ctx.restoreGState()
    rounded(389,237,246,45,22);ctx.setFillColor(rgb(0xffffff));ctx.fillPath()
    let image=ctx.makeImage()!,target=CGImageDestinationCreateWithURL(url as CFURL,UTType.png.identifier as CFString,1,nil)!
    CGImageDestinationAddImage(target,image,nil)
    precondition(CGImageDestinationFinalize(target))
}
for size in [16,32,128,256,512] {
    for scale in [1,2] {
        let stem="icon_\(size)x\(size)"+(scale==2 ? "@2x":"")
        draw(size*scale,to:folder.appendingPathComponent(stem+".png"))
    }
}

// Emit the documented PNG-based icon family directly, including retina representations.
func chunk(_ id:String,_ image:Data) -> Data {
    var n=UInt32(image.count+8).bigEndian
    var header=Data(id.utf8)
    withUnsafeBytes(of:&n){header.append(contentsOf:$0)}
    header.append(image)
    return header
}
let tags=["icp4","ic11","icp5","ic12","ic07","ic13","ic08","ic14","ic09","ic10"]
var body=Data(), index=0
for size in [16,32,128,256,512] {
    for scale in [1,2] {
        let name="icon_\(size)x\(size)"+(scale==2 ? "@2x":"")+".png"
        body.append(chunk(tags[index],try Data(contentsOf:folder.appendingPathComponent(name))))
        index+=1
    }
}
try chunk("icns",body).write(to:URL(fileURLWithPath:CommandLine.arguments[2]))
