// SoftProjector web remote: macOS "App Nap" guard.
//
// When the program window is covered by other windows (OBS, a browser...), macOS may put the
// program into "App Nap": timers and network answers get delayed by seconds. That would make the
// tablets feel slow. This tells macOS that the program must stay fully awake while the web remote
// is running. The Mac may still go to sleep by itself when it is idle.
//
// Written without Qt headers on purpose (they clash with some Apple headers).

#import <Foundation/Foundation.h>

void remotePreventAppNap()
{
    static id activity = nil;
    if (activity != nil)
        return;

    activity = [[NSProcessInfo processInfo]
        beginActivityWithOptions:(NSActivityUserInitiatedAllowingIdleSystemSleep | NSActivityLatencyCritical)
                          reason:@"SoftProjector web remote must answer tablets while in the background"];
    [activity retain]; // this file is compiled without ARC
}
