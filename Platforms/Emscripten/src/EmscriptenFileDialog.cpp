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
#include "EmscriptenBrowserObject.hpp"
#include "DebugUtilities.hpp"

#include <cstdlib>
#include <memory>
#include <utility>

#include <emscripten/threading.h>

namespace Diligent
{

extern "C"
{
    uint32_t ShowBrowserPicker(int32_t Type, const Char* Extensions, const Char* Description, const Char* DefaultFileName, int32_t Option, uint32_t* Count);
    uint32_t GetBrowserPickerEntry(uint32_t Selection, uint32_t Index, char** Name);
}

namespace
{

enum class PickerType : int32_t
{
    OpenFiles     = 0,
    OpenDirectory = 1,
    SaveFile      = 2
};

struct PickerSelection
{
    EmscriptenBrowserObject Object;
    uint32_t                Count;
};

PickerSelection ShowPicker(PickerType Type, const FileDialogAttribs& Attribs)
{
    DEV_CHECK_ERR(emscripten_is_main_browser_thread(), "File dialogs must be opened on the main browser thread");

    const bool Option = Type == PickerType::OpenDirectory ?
        (Attribs.Flags & FILE_DIALOG_FLAG_READ_WRITE) != 0 :
        (Attribs.Flags & FILE_DIALOG_FLAG_MULTI_SELECT) != 0;
    uint32_t   Count = 0;
    const auto Id    = ShowBrowserPicker(static_cast<int32_t>(Type), Attribs.Extensions, Attribs.Description, Attribs.DefaultFileName, Option, &Count);
    return {EmscriptenBrowserObject{Id}, Count};
}

FileSystemLocation ReadPickerEntry(const PickerSelection& Selection, uint32_t Index)
{
    char*          Name = nullptr;
    const uint32_t Id   = GetBrowserPickerEntry(Selection.Object.GetId(), Index, &Name);

    std::unique_ptr<char, decltype(&std::free)> EntryName{Name, &std::free};
    if (Id == 0)
    {
        LOG_ERROR_MESSAGE("Failed to read file picker selection");
        return {};
    }

    auto Object = EmscriptenBrowserObject::Adopt(Id);
    return FileSystemLocation{std::move(Object), EntryName.get()};
}

FileSystemLocation PickOne(PickerType Type, const FileDialogAttribs& Attribs)
{
    const auto Selection = ShowPicker(Type, Attribs);
    return Selection.Count != 0 ? ReadPickerEntry(Selection, 0) : FileSystemLocation{};
}

} // namespace

std::vector<FileSystemLocation> FileDialog::OpenFiles(const FileDialogAttribs& Attribs)
{
    const auto Selection = ShowPicker(PickerType::OpenFiles, Attribs);

    std::vector<FileSystemLocation> Files;
    Files.reserve(Selection.Count);
    for (uint32_t Index = 0; Index < Selection.Count; ++Index)
    {
        auto File = ReadPickerEntry(Selection, Index);
        if (!File)
            return {};
        Files.emplace_back(std::move(File));
    }
    return Files;
}

FileSystemLocation FileDialog::OpenDirectory(const FileDialogAttribs& Attribs)
{
    return PickOne(PickerType::OpenDirectory, Attribs);
}

FileSystemLocation FileDialog::SaveFile(const FileDialogAttribs& Attribs)
{
    return PickOne(PickerType::SaveFile, Attribs);
}

} // namespace Diligent
