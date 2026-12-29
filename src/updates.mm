#import <AppKit/AppKit.h>
#import <Sparkle/Sparkle.h>

#include "updates.h"
#include "window.h"
#include <QPointer>

@interface OriginUpdateDelegate : NSObject <SPUUpdaterDelegate> {
@public
    QPointer<origin::Window> window;
}
@end

@implementation OriginUpdateDelegate
// Called on the main thread before Sparkle starts terminating the host.
// Decline the restart if a file operation or a sidecar conflict needs attention.
- (BOOL)updaterShouldRelaunchApplication:(SPUUpdater *)updater {
    return window && window->prepareForUpdate();
}
@end

void origin::startUpdates(Window &window) {
    if(QGuiApplication::platformName()!="cocoa")return;
    auto *delegate=[OriginUpdateDelegate new];
    delegate->window=&window;
    auto *controller=[[SPUStandardUpdaterController alloc] initWithStartingUpdater:NO
        updaterDelegate:delegate userDriverDelegate:nil];
    NSError *error=nil;
    if(![controller.updater startUpdater:&error]) {
        qWarning()<<"Could not start Sparkle"<<QString::fromNSString(error.localizedDescription);
        return;
    }
    window.enableUpdates({
        [controller,delegate] {
            // Sparkle references its delegate weakly. Retain it with this menu action.
            (void)delegate;
            [controller checkForUpdates:nil];
        },
        [controller]{return bool(controller.updater.automaticallyChecksForUpdates);},
        [controller](bool enable){controller.updater.automaticallyChecksForUpdates=enable;}
    });
}
