#include "Contexts/Editor/Services/LocalDataService.h"

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

// The Trash rather than a delete: a project can be a source tree someone keeps
// in git, and Home's delete is one click on a row (one-project-shape.md D2a).
bool LocalDataService::MoveProjectToTrash(const std::string& projectDirectory, std::string& outReason)
{
    @autoreleasepool
    {
        NSString* path = [NSString stringWithUTF8String:projectDirectory.c_str()];
        if (path == nil)
        {
            outReason = "the path is not valid UTF-8";
            return false;
        }

        NSError* error = nil;
        BOOL moved = [[NSFileManager defaultManager] trashItemAtURL:[NSURL fileURLWithPath:path]
                                                   resultingItemURL:nil
                                                              error:&error];
        if (!moved)
        {
            outReason = error != nil ? std::string([[error localizedDescription] UTF8String]) : "unknown";
            return false;
        }

        return true;
    }
}

namespace
{
    // The panel while it is up (retained: this file is not under ARC), and
    // its answer until TakeFolderChoice takes it. Main thread only: the
    // completion handler runs from the main thread's event loop, which
    // glfwPollEvents turns every frame.
    NSOpenPanel* g_folderPanel = nil;
    LocalDataService::FolderChoice g_folderChoice = LocalDataService::FolderChoice::None;
    std::string g_chosenFolder;
}

bool LocalDataService::BeginChoosingFolder(const std::string& prompt, std::string& outReason, Choosing choosing)
{
    if (g_folderPanel != nil)
    {
        outReason = "the folder picker is already open";
        return false;
    }

    @autoreleasepool
    {
        NSOpenPanel* panel = [NSOpenPanel openPanel];
        if (panel == nil)
        {
            outReason = "the system would not make a folder picker";
            return false;
        }

        // Any file may be chosen for an icon: one that gives none is refused
        // where it is read (IconFile::ReadOrMake), with the reason.
        const bool isFolder = choosing == Choosing::Folder;
        [panel setCanChooseDirectories:isFolder ? YES : NO];
        [panel setCanChooseFiles:isFolder ? NO : YES];
        [panel setAllowsMultipleSelection:NO];
        [panel setCanCreateDirectories:NO];
        [panel setPrompt:@"Open"];
        NSString* message = [NSString stringWithUTF8String:prompt.c_str()];
        if (message != nil)
        {
            [panel setMessage:message];
        }

        g_folderPanel = [panel retain];
        g_folderChoice = FolderChoice::None;
        g_chosenFolder.clear();

        // Non-modal: the editor's window keeps drawing and answering behind it.
        [panel beginWithCompletionHandler:^(NSModalResponse response)
        {
            if (response == NSModalResponseOK && [[panel URLs] count] > 0)
            {
                const char* path = [[[[panel URLs] objectAtIndex:0] path] UTF8String];
                g_chosenFolder = path != nullptr ? path : "";
                g_folderChoice = g_chosenFolder.empty() ? FolderChoice::Cancelled : FolderChoice::Chosen;
            }
            else
            {
                g_folderChoice = FolderChoice::Cancelled;
            }

            // Released once the handler has returned: the panel is still
            // calling it.
            NSOpenPanel* finished = g_folderPanel;
            g_folderPanel = nil;
            dispatch_async(dispatch_get_main_queue(), ^{
                [finished release];
            });
        }];
        [NSApp activateIgnoringOtherApps:YES];
        [panel makeKeyAndOrderFront:nil];
        return true;
    }
}

bool LocalDataService::IsChoosingFolder()
{
    return g_folderPanel != nil;
}

LocalDataService::FolderChoice LocalDataService::TakeFolderChoice(std::string& outFolder)
{
    FolderChoice choice = g_folderChoice;
    if (choice == FolderChoice::Chosen)
    {
        outFolder = g_chosenFolder;
    }
    g_folderChoice = FolderChoice::None;
    g_chosenFolder.clear();
    return choice;
}

void LocalDataService::StopChoosingFolder()
{
    if (g_folderPanel != nil)
    {
        // Ends it as its Cancel would, through the completion handler.
        [g_folderPanel cancel:nil];
    }
    g_folderChoice = FolderChoice::None;
    g_chosenFolder.clear();
}

bool LocalDataService::OpenWithSystem(const std::string& target, std::string& outReason)
{
    @autoreleasepool
    {
        NSString* text = [NSString stringWithUTF8String:target.c_str()];
        if (text == nil)
        {
            outReason = "it is not valid UTF-8";
            return false;
        }

        NSURL* url = [text hasPrefix:@"https://"] ? [NSURL URLWithString:text] : [NSURL fileURLWithPath:text];
        if (url == nil)
        {
            outReason = "it is not an address";
            return false;
        }

        if (![[NSWorkspace sharedWorkspace] openURL:url])
        {
            outReason = "the system has nothing to open it with";
            return false;
        }

        return true;
    }
}

std::string LocalDataService::DesktopDirectory()
{
    @autoreleasepool
    {
        NSArray<NSString*>* paths = NSSearchPathForDirectoriesInDomains(NSDesktopDirectory, NSUserDomainMask, YES);
        if (paths.count == 0)
        {
            return std::string();
        }
        return std::string([paths.firstObject fileSystemRepresentation]);
    }
}

bool LocalDataService::CopyPngToClipboard(const std::vector<unsigned char>& png, std::string& outReason)
{
    @autoreleasepool
    {
        NSData* data = [NSData dataWithBytes:png.data() length:png.size()];
        NSImage* image = [[NSImage alloc] initWithData:data];
        if (image == nil)
        {
            outReason = "the picture could not be read back";
            return false;
        }

        // The image writes TIFF, which every application pastes; the PNG
        // itself beside it keeps the picture exact for those that read it.
        NSPasteboard* pasteboard = [NSPasteboard generalPasteboard];
        [pasteboard clearContents];
        if (![pasteboard writeObjects:@[ image ]])
        {
            outReason = "the pasteboard refused the picture";
            return false;
        }
        [pasteboard setData:data forType:NSPasteboardTypePNG];
        return true;
    }
}
