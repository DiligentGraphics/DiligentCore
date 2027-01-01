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

#pragma once

#include <vector>

#include "FileSystemLocation.hpp"
#include "../../Primitives/interface/FlagEnum.h"

namespace Diligent
{

enum FILE_DIALOG_FLAGS : Uint32
{
    FILE_DIALOG_FLAG_NONE         = 0,
    FILE_DIALOG_FLAG_MULTI_SELECT = 1u << 0,
    FILE_DIALOG_FLAG_READ_WRITE   = 1u << 1 // Request write permission when selecting a browser directory.
};
DEFINE_FLAG_ENUM_OPERATORS(FILE_DIALOG_FLAGS);

struct FileDialogAttribs
{
    const Char*       Title           = nullptr;
    const Char*       DefaultFileName = nullptr;
    const Char*       Description     = nullptr;
    const Char*       Extensions      = nullptr; // Semicolon-separated extensions with leading dots (e.g. ".png;.jpg").
    FILE_DIALOG_FLAGS Flags           = FILE_DIALOG_FLAG_NONE;
};

/// On Web, call from a JSPI-enabled entry point during user activation.
struct FileDialog
{
    static std::vector<FileSystemLocation> OpenFiles(const FileDialogAttribs& Attribs = {});
    static FileSystemLocation              OpenDirectory(const FileDialogAttribs& Attribs = {});
    static FileSystemLocation              SaveFile(const FileDialogAttribs& Attribs = {});
};

} // namespace Diligent
