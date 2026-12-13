/*
 *  Copyright 2026 Diligent Graphics LLC
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 *
 *  In no event and under no legal theory, whether in tort (including negligence),
 *  contract, or otherwise, unless required by applicable law (such as deliberate
 *  and grossly negligent acts) or agreed to in writing, shall any Contributor be
 *  liable for any damages, including any direct, indirect, special, incidental,
 *  or consequential damages of any character arising as a result of this License or
 *  out of the use or inability to use the software (including but not limited to damages
 *  for loss of goodwill, work stoppage, computer failure or malfunction, or any and
 *  all other commercial damages or losses), even if such Contributor has been advised
 *  of the possibility of such damages.
 */

#include "../../interface/FileDialog.hpp"

#include <string_view>
#include <utility>
#import <Cocoa/Cocoa.h>

#include "DebugUtilities.hpp"
#include "../../../Common/interface/StringTools.hpp"

namespace Diligent
{
namespace
{

void SetTitle(NSSavePanel* Panel, const FileDialogAttribs& Attribs)
{
    if (Attribs.Title && Attribs.Title[0] != '\0')
    {
        NSString* Title = [NSString stringWithUTF8String:Attribs.Title];
        if (Title)
            Panel.title = Title;
    }
}

void SetFilter(NSSavePanel* Panel, const FileDialogAttribs& Attribs)
{
    const std::string_view Filter{Attribs.Extensions ? Attribs.Extensions : ""};
    if (Filter.empty())
        return;

    NSMutableArray<NSString*>* ExtensionNames = [NSMutableArray array];
    SplitString(Filter.data(), Filter.data() + Filter.size(), ";", [&](auto Begin, auto End) {
        VERIFY(*Begin == '.' && End - Begin > 1, "Invalid file extension");
        const String Extension{Begin + 1, End};
        NSString*    Name = [NSString stringWithUTF8String:Extension.c_str()];
        if (Name.length != 0)
            [ExtensionNames addObject:Name];
    });
    if (ExtensionNames.count != 0)
    {
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
        Panel.allowedFileTypes = ExtensionNames;
#pragma clang diagnostic pop
    }
}

std::string GetPath(NSURL* URL)
{
    const char* Path = URL.path.UTF8String;
    return Path ? Path : "";
}

} // namespace

std::vector<FileSystemLocation> FileDialog::OpenFiles(const FileDialogAttribs& Attribs)
{
    DEV_CHECK_ERR([NSThread isMainThread], "File dialogs must be opened on the main thread");
    NSOpenPanel* Panel            = [NSOpenPanel openPanel];
    Panel.canChooseFiles          = YES;
    Panel.canChooseDirectories    = NO;
    Panel.allowsMultipleSelection = (Attribs.Flags & FILE_DIALOG_FLAG_MULTI_SELECT) != 0;
    SetFilter(Panel, Attribs);
    SetTitle(Panel, Attribs);
    if ([Panel runModal] != NSModalResponseOK)
        return {};

    std::vector<FileSystemLocation> Files;
    Files.reserve(Panel.URLs.count);
    for (NSURL* URL in Panel.URLs)
    {
        std::string Path = GetPath(URL);
        if (Path.empty())
        {
            LOG_ERROR_MESSAGE("Failed to get selected file path");
            return {};
        }
        Files.emplace_back(FileSystemLocation::FromNativePath(std::move(Path)));
    }
    return Files;
}

FileSystemLocation FileDialog::OpenDirectory(const FileDialogAttribs& Attribs)
{
    DEV_CHECK_ERR([NSThread isMainThread], "File dialogs must be opened on the main thread");
    NSOpenPanel* Panel            = [NSOpenPanel openPanel];
    Panel.canChooseFiles          = NO;
    Panel.canChooseDirectories    = YES;
    Panel.allowsMultipleSelection = NO;
    SetTitle(Panel, Attribs);
    if ([Panel runModal] != NSModalResponseOK)
        return {};

    std::string Path = GetPath(Panel.URL);
    if (Path.empty())
    {
        LOG_ERROR_MESSAGE("Failed to get selected directory path");
        return {};
    }
    return FileSystemLocation::FromNativePath(std::move(Path));
}

FileSystemLocation FileDialog::SaveFile(const FileDialogAttribs& Attribs)
{
    DEV_CHECK_ERR([NSThread isMainThread], "File dialogs must be opened on the main thread");
    NSSavePanel* Panel         = [NSSavePanel savePanel];
    Panel.canCreateDirectories = YES;
    SetFilter(Panel, Attribs);
    if (Attribs.DefaultFileName && Attribs.DefaultFileName[0] != '\0')
    {
        NSString* Name = [NSString stringWithUTF8String:Attribs.DefaultFileName];
        if (Name)
            Panel.nameFieldStringValue = Name;
    }
    SetTitle(Panel, Attribs);
    if ([Panel runModal] != NSModalResponseOK)
        return {};

    std::string Path = GetPath(Panel.URL);
    if (Path.empty())
    {
        LOG_ERROR_MESSAGE("Failed to get selected file path");
        return {};
    }
    return FileSystemLocation::FromNativePath(std::move(Path));
}

} // namespace Diligent
