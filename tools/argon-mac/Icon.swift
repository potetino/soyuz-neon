import AppKit
let folder=URL(fileURLWithPath:CommandLine.arguments[1])
for n in [16,32,128,256,512] {
    for scale in [1,2]{
        let w=n*scale
        let bitmap=NSBitmapImageRep(bitmapDataPlanes:nil,pixelsWide:w,pixelsHigh:w,bitsPerSample:8,samplesPerPixel:4,hasAlpha:true,isPlanar:false,colorSpaceName:.deviceRGB,bytesPerRow:0,bitsPerPixel:0)!
        NSGraphicsContext.saveGraphicsState()
        NSGraphicsContext.current=NSGraphicsContext(bitmapImageRep:bitmap)
        let ctx=NSGraphicsContext.current!.cgContext
        ctx.scaleBy(x:CGFloat(w)/1024,y:CGFloat(w)/1024)
        func hex(_ value:Int)->NSColor{
            NSColor(srgbRed:CGFloat(value>>16)/255,green:CGFloat(value>>8&255)/255,blue:CGFloat(value&255)/255,alpha:1)
        }
        let bounds=NSRect(x:96,y:96,width:832,height:832)
        let icon=NSBezierPath(roundedRect:bounds,xRadius:188,yRadius:188)
        ctx.saveGState()
        ctx.setShadow(offset:CGSize(width:0,height:-16),blur:24,color:NSColor.black.withAlphaComponent(0.25).cgColor)
        hex(0x123744).setFill();icon.fill()
        ctx.restoreGState()
        NSGradient(starting:hex(0x173d52),ending:hex(0x081922))!.draw(in:icon,angle:270)
        hex(0x295063).setStroke();icon.lineWidth=6;icon.stroke()
        func arrow(_ y:CGFloat,_ color:Int,_ left:Bool){
            ctx.saveGState()
            ctx.translateBy(x:left ? 1024:0,y:y)
            if left {ctx.scaleBy(x:-1,y:1)}
            let a=NSBezierPath()
            a.move(to:NSPoint(x:292,y:0));a.line(to:NSPoint(x:720,y:0))
            a.move(to:NSPoint(x:605,y:116));a.line(to:NSPoint(x:722,y:0));a.line(to:NSPoint(x:605,y:-116))
            a.lineCapStyle = .round;a.lineJoinStyle = .round;a.lineWidth=82
            ctx.setShadow(offset:.zero,blur:34,color:hex(color).withAlphaComponent(0.4).cgColor)
            hex(color).setStroke();a.stroke()
            ctx.restoreGState()
        }
        arrow(642,0x50f1cd,false)
        arrow(382,0xffc169,true)
        NSGraphicsContext.restoreGraphicsState()
        try bitmap.representation(using:.png,properties:[:])!.write(to:folder.appendingPathComponent("icon_\(n)x\(n)"+(scale==1 ? "":"@2x")+".png"))
    }
}
