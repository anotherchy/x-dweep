// Scales a small icon up with nearest-neighbour sampling, centred on an
// opaque 1024x1024 square filled with its top-left pixel's colour (iOS
// app icons must be opaque).
//   upscale_icon <in.png> <out.png>
import CoreGraphics
import Foundation
import ImageIO
import UniformTypeIdentifiers

let args = CommandLine.arguments
let src = CGImageSourceCreateWithURL(URL(fileURLWithPath: args[1]) as CFURL, nil)!
let img = CGImageSourceCreateImageAtIndex(src, 0, nil)!
let size = 1024
let ctx = CGContext(data: nil, width: size, height: size, bitsPerComponent: 8, bytesPerRow: 0,
                    space: CGColorSpaceCreateDeviceRGB(),
                    bitmapInfo: CGImageAlphaInfo.noneSkipLast.rawValue)!
// The corner colour of the icon, as the background.
let probe = CGContext(data: nil, width: 1, height: 1, bitsPerComponent: 8, bytesPerRow: 4,
                      space: CGColorSpaceCreateDeviceRGB(),
                      bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue)!
probe.draw(img, in: CGRect(x: 0, y: 1 - img.height, width: img.width, height: img.height))
let p = probe.data!.assumingMemoryBound(to: UInt8.self)
let a = max(CGFloat(p[3]) / 255, 0.0001)
ctx.setFillColor(red: CGFloat(p[0]) / 255 / a, green: CGFloat(p[1]) / 255 / a,
                 blue: CGFloat(p[2]) / 255 / a, alpha: 1)
if p[3] < 128 { ctx.setFillColor(red: 0.16, green: 0.45, blue: 0.13, alpha: 1) }
ctx.fill(CGRect(x: 0, y: 0, width: size, height: size))
ctx.interpolationQuality = .none
let scale = (size * 9 / 10) / img.width
let w = img.width * scale, h = img.height * scale
ctx.draw(img, in: CGRect(x: (size - w) / 2, y: (size - h) / 2, width: w, height: h))
let dst = CGImageDestinationCreateWithURL(URL(fileURLWithPath: args[2]) as CFURL,
                                          UTType.png.identifier as CFString, 1, nil)!
CGImageDestinationAddImage(dst, ctx.makeImage()!, nil)
CGImageDestinationFinalize(dst)
