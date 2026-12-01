#import <Cocoa/Cocoa.h>
#import <Metal/Metal.h>
#import <MetalKit/MetalKit.h>
#include "gui.hpp"
#include "imgui.h"
#include "implot.h"
#include "imgui_impl_osx.h"
#include "imgui_impl_metal.h"
#include <cstdio>
#include <algorithm>
#include <memory>

namespace {
GuiOptions launch_options;
std::unique_ptr<Dashboard> dashboard;
bool context_ready = false;
void stop_application() {
    if (dashboard) dashboard->shutdown();
    [NSApp stop:nil];
    [NSApp postEvent:[NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint
        modifierFlags:0 timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:NO];
}
}
@interface SDRView : NSViewController<MTKViewDelegate,NSWindowDelegate>
@property(nonatomic,strong) id<MTLDevice> device;
@property(nonatomic,strong) id<MTLCommandQueue> queue;
@property(nonatomic) int frames;
@property(nonatomic) BOOL captured;
@end
@implementation SDRView
- (void)loadView {
    self.device = MTLCreateSystemDefaultDevice();
    if (!self.device) { std::fprintf(stderr,"Metal device unavailable\n"); stop_application(); return; }
    self.queue = [self.device newCommandQueue];
    MTKView* view = [[MTKView alloc] initWithFrame:NSMakeRect(0,0,1440,900) device:self.device];
    view.preferredFramesPerSecond = 60;
    view.framebufferOnly = NO;
    view.clearColor = MTLClearColorMake(0.035,0.052,0.078,1);
    self.view = view;
    IMGUI_CHECKVERSION(); ImGui::CreateContext(); ImPlot::CreateContext();
    const auto screenScale = NSScreen.mainScreen.backingScaleFactor;
    setup_gui_style(screenScale > 0 ? float(screenScale) : 2.0f);
    ImGui_ImplMetal_Init(self.device); ImGui_ImplOSX_Init(view);
    dashboard = std::make_unique<Dashboard>(launch_options);
    context_ready = true;
    view.delegate = self;
}
- (void)drawInMTKView:(MTKView*)view {
    @autoreleasepool {
        if (!context_ready) return;
        MTLRenderPassDescriptor* pass = view.currentRenderPassDescriptor;
        id<CAMetalDrawable> drawable = view.currentDrawable;
        if (!pass || !drawable) return;
        auto& io=ImGui::GetIO();
        io.DisplaySize=ImVec2(float(view.bounds.size.width),float(view.bounds.size.height));
        const auto screenScale=view.window.screen.backingScaleFactor;
        const float scale=screenScale > 0 ? float(screenScale) : 2.0f;
        io.DisplayFramebufferScale=ImVec2(scale,scale);
        ImGui_ImplMetal_NewFrame(pass); ImGui_ImplOSX_NewFrame(view); ImGui::NewFrame();
        dashboard->draw(); ImGui::Render();
        id<MTLCommandBuffer> command=[self.queue commandBuffer];
        id<MTLRenderCommandEncoder> encoder=[command renderCommandEncoderWithDescriptor:pass];
        ImGui_ImplMetal_RenderDrawData(ImGui::GetDrawData(),command,encoder); [encoder endEncoding];
        ++self.frames;
        const bool capture=!launch_options.screenshot.empty() && !self.captured && self.frames>=(launch_options.frames?launch_options.frames:120);
        id<MTLBuffer> pixels=nil;
        const NSUInteger width=drawable.texture.width,height=drawable.texture.height,row=((width*4+255)/256)*256;
        if(capture) {
            pixels=[self.device newBufferWithLength:row*height options:MTLResourceStorageModeShared];
            id<MTLBlitCommandEncoder> blit=[command blitCommandEncoder];
            [blit copyFromTexture:drawable.texture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0,0,0)
                sourceSize:MTLSizeMake(width,height,1) toBuffer:pixels destinationOffset:0 destinationBytesPerRow:row destinationBytesPerImage:row*height];
            [blit endEncoding];
        }
        [command presentDrawable:drawable]; [command commit];
        if(capture) {
            [command waitUntilCompleted];
            NSBitmapImageRep* bitmap=[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:nil pixelsWide:width pixelsHigh:height
                bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:width*4 bitsPerPixel:32];
            const auto* src=static_cast<const unsigned char*>(pixels.contents); auto* dst=bitmap.bitmapData;
            for(NSUInteger y=0;y<height;++y)for(NSUInteger x=0;x<width;++x){
                dst[(y*width+x)*4]=src[y*row+x*4+2];dst[(y*width+x)*4+1]=src[y*row+x*4+1];
                dst[(y*width+x)*4+2]=src[y*row+x*4];dst[(y*width+x)*4+3]=255;
            }
            NSData* png=[bitmap representationUsingType:NSBitmapImageFileTypePNG properties:@{}];
            const BOOL saved=[png writeToFile:[NSString stringWithUTF8String:launch_options.screenshot.c_str()] atomically:YES];
            std::fprintf(stderr,"Screenshot %s: %s\n",saved?"saved":"failed",launch_options.screenshot.c_str());
            self.captured=YES;
        }
        if(launch_options.frames>0 && self.frames>=launch_options.frames) dispatch_async(dispatch_get_main_queue(),^{stop_application();});
    }
}
- (void)mtkView:(MTKView*)view drawableSizeWillChange:(CGSize)size { (void)view;(void)size; }
- (void)windowWillClose:(NSNotification*)notification { (void)notification; stop_application(); }
@end

@interface SDRApp : NSObject<NSApplicationDelegate>
@property(nonatomic,strong) NSWindow* window;
@property(nonatomic,strong) SDRView* controller;
@end
@implementation SDRApp
- (void)applicationDidFinishLaunching:(NSNotification*)notification {
    (void)notification;
    NSMenu* menu=[[NSMenu alloc] init]; NSMenuItem* root=[[NSMenuItem alloc] init]; [menu addItem:root];
    NSMenu* appmenu=[[NSMenu alloc] init];
    [appmenu addItemWithTitle:@"Quit Pluto I/Q" action:@selector(terminate:) keyEquivalent:@"q"]; root.submenu=appmenu; NSApp.mainMenu=menu;
    self.controller=[[SDRView alloc] init];
    NSRect screen=NSScreen.mainScreen.visibleFrame;
    NSRect rect=NSMakeRect(0,0,std::min(1440.0,screen.size.width-30),std::min(900.0,screen.size.height-35));
    self.window=[[NSWindow alloc] initWithContentRect:rect styleMask:NSWindowStyleMaskTitled|NSWindowStyleMaskClosable|NSWindowStyleMaskMiniaturizable|NSWindowStyleMaskResizable backing:NSBackingStoreBuffered defer:NO];
    self.window.title=@"Pluto — сырые I/Q";
    self.window.contentMinSize=NSMakeSize(1120,740); self.window.contentViewController=self.controller;
    self.window.delegate=self.controller; [self.window center]; [self.window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)sender { (void)sender;stop_application();return NSTerminateCancel; }
@end

int run_native_gui(const GuiOptions& options) {
    launch_options=options;
    @autoreleasepool {
        [NSApplication sharedApplication]; [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        SDRApp* delegate=[[SDRApp alloc] init]; NSApp.delegate=delegate;
        [NSApp run];
        dashboard.reset();
        if(context_ready){ImGui_ImplMetal_Shutdown();ImGui_ImplOSX_Shutdown();ImPlot::DestroyContext();ImGui::DestroyContext();context_ready=false;}
        [delegate.window orderOut:nil];
    }
    return 0;
}
