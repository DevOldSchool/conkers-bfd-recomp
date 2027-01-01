// Saves the game's finished picture, for tools/split_screen_test.py (macOS). Loaded into the game with
// DYLD_INSERT_LIBRARIES; the game itself has no part in it. To ask for a picture, write its path
// (<name>.ppm) to the file CONKER_PICTURE_REQUEST names, renamed into place: the next picture the game
// presents is saved there as it is, whatever covers the window, and the request is removed.
// The window is kept off the screen and never takes the focus. WINDOW_SIZE=<width>x<height> sets the
// size of its content in points at the first picture.
#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#import <objc/runtime.h>

static IMP g_present;
static IMP g_next_drawable;
static IMP g_order_window;
static NSString* g_request;

static void save(id<CAMetalDrawable> drawable, NSString* path) {
    IOSurfaceRef surface = drawable.texture.iosurface;
    const MTLPixelFormat format = drawable.texture.pixelFormat;
    const bool bgra = format == MTLPixelFormatBGRA8Unorm || format == MTLPixelFormatBGRA8Unorm_sRGB;
    const bool rgba = format == MTLPixelFormatRGBA8Unorm || format == MTLPixelFormatRGBA8Unorm_sRGB;
    if (surface == NULL || !(bgra || rgba)) {
        fprintf(stderr, "[picture] cannot read format %lu\n", (unsigned long)format);
        return;
    }
    IOSurfaceLock(surface, kIOSurfaceLockReadOnly, NULL);
    const size_t width = drawable.texture.width, height = drawable.texture.height;
    const size_t row = IOSurfaceGetBytesPerRow(surface);
    const uint8_t* from = IOSurfaceGetBaseAddress(surface);
    NSMutableData* out = [[NSString stringWithFormat:@"P6\n%zu %zu\n255\n", width, height]
        dataUsingEncoding:NSASCIIStringEncoding].mutableCopy;
    const size_t start = out.length;
    out.length += width * height * 3;
    uint8_t* to = (uint8_t*)out.mutableBytes + start;
    uint8_t* line = malloc(width * 4);  // copied first: the surface's memory is slow to read a byte at a time
    for (size_t y = 0; y < height; y++) {
        memcpy(line, from + y * row, width * 4);
        const uint8_t* p = line;
        for (size_t x = 0; x < width; x++, p += 4, to += 3) {
            to[0] = p[bgra ? 2 : 0], to[1] = p[1], to[2] = p[bgra ? 0 : 2];
        }
    }
    free(line);
    IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, NULL);
    [out writeToFile:path atomically:YES];
    fprintf(stderr, "[picture] saved %s %zux%zu\n", path.lastPathComponent.UTF8String, width, height);
}

// The game waits for the GPU to finish the picture before it presents it, so it can be read here.
static void present(id<CAMetalDrawable> self, SEL command) {
    if (access(g_request.fileSystemRepresentation, R_OK) == 0) {
        NSString* path = [NSString stringWithContentsOfFile:g_request encoding:NSUTF8StringEncoding error:nil];
        [NSFileManager.defaultManager removeItemAtPath:g_request error:nil];
        save(self, [path stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceAndNewlineCharacterSet]);
    }
    ((void (*)(id, SEL))g_present)(self, command);
}

static id next_drawable(CAMetalLayer* self, SEL command) {
    self.framebufferOnly = NO;  // or the picture is kept in a form only the GPU reads
    id drawable = ((id (*)(id, SEL))g_next_drawable)(self, command);
    static dispatch_once_t once;
    if (drawable != nil) {
        dispatch_once(&once, ^{
            g_present = method_setImplementation(class_getInstanceMethod([drawable class], @selector(present)), (IMP)present);
            int width = 0, height = 0;
            const char* size = getenv("WINDOW_SIZE");
            if (size != NULL && sscanf(size, "%dx%d", &width, &height) == 2) {
                dispatch_async(dispatch_get_main_queue(), ^{
                    for (NSWindow* window in NSApp.windows) {
                        if (window.contentView.bounds.size.width > 300) [window setContentSize:NSMakeSize(width, height)];
                    }
                });
            }
        });
    }
    return drawable;
}

static void order_front(NSWindow* self, SEL command, id sender) {
    [self setFrameOrigin:NSMakePoint(-20000, -20000)];
    ((void (*)(id, SEL, NSInteger, NSInteger))g_order_window)(self, @selector(orderWindow:relativeTo:), NSWindowBelow, 0);
}
static void order_front_regardless(NSWindow* self, SEL command) { order_front(self, command, nil); }
static NSRect constrain(NSWindow* self, SEL command, NSRect frame, NSScreen* screen) { return frame; }
static void activate(NSApplication* self, SEL command, BOOL others) {}

static void replace(Class class, SEL selector, IMP with) {
    method_setImplementation(class_getInstanceMethod(class, selector), with);
}

__attribute__((constructor)) static void begin(void) {
    const char* request = getenv("CONKER_PICTURE_REQUEST");
    if (request == NULL) return;
    g_request = [NSString stringWithUTF8String:request].copy;
    g_next_drawable = method_setImplementation(class_getInstanceMethod([CAMetalLayer class], @selector(nextDrawable)), (IMP)next_drawable);
    g_order_window = class_getMethodImplementation([NSWindow class], @selector(orderWindow:relativeTo:));
    replace([NSWindow class], @selector(makeKeyAndOrderFront:), (IMP)order_front);
    replace([NSWindow class], @selector(orderFront:), (IMP)order_front);
    replace([NSWindow class], @selector(orderFrontRegardless), (IMP)order_front_regardless);
    replace([NSWindow class], @selector(constrainFrameRect:toScreen:), (IMP)constrain);
    replace([NSApplication class], @selector(activateIgnoringOtherApps:), (IMP)activate);
}
