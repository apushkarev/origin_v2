#import <AppKit/AppKit.h>
#include "window.h"

// Keep the extension check identical to drag and drop. Some converters
// register their own UTIs for DNG, and directories must stay navigable.
@interface OriginRawPanelDelegate : NSObject <NSOpenSavePanelDelegate>
@end
@implementation OriginRawPanelDelegate
- (BOOL)panel:(id)sender shouldEnableURL:(NSURL *)url {
    if(!url.isFileURL)return NO;
    if(url.hasDirectoryPath)return YES;
    NSNumber *directory=nil;
    [url getResourceValue:&directory forKey:NSURLIsDirectoryKey error:nil];
    return directory.boolValue || origin::RawPhoto::accepts(QString::fromNSString(url.path));
}
@end

namespace origin {
void Window::chooseNativeFiles() {
    auto *view=(__bridge NSView *)(void *)winId();
    NSOpenPanel *panel=NSOpenPanel.openPanel;
    panel.canChooseFiles=YES;
    panel.canChooseDirectories=YES;
    panel.allowsMultipleSelection=YES;
    panel.resolvesAliases=YES;
    panel.prompt=@"Open";
    panel.title=@"Open RAW photos or a folder";
    auto *filter=[OriginRawPanelDelegate new];
    panel.delegate=filter;
    QPointer<Window> owner(this);
    [panel beginSheetModalForWindow:view.window completionHandler:^(NSModalResponse response) {
        // The delegate property is weak. Retain it until the sheet has closed.
        if(panel.delegate==filter)panel.delegate=nil;
        if(!owner || response!=NSModalResponseOK)return;
        QStringList paths;
        for(NSURL *url in panel.URLs)paths<<QString::fromNSString(url.path);
        QTimer::singleShot(0,owner,[owner,paths]{owner->openFiles(paths);});
    }];
}
} // namespace origin
