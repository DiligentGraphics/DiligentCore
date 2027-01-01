/*
 *  Copyright 2019-2024 Diligent Graphics LLC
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

#include <functional>
#include <variant>

#include "../../Basic/interface/BasicFileSystem.hpp"
#include "../../Basic/interface/StandardFile.hpp"
#include "../../Linux/interface/LinuxFileSystem.hpp"
#include "EmscriptenBrowserObject.hpp"

namespace Diligent
{

/// Browser file I/O on the main browser thread requires a JSPI-enabled call stack.
/// Do not access the same file concurrently.
class EmscriptenFile final : public BasicFile
{
public:
    ~EmscriptenFile() override;

    EmscriptenFile(const EmscriptenFile&) = delete;

    EmscriptenFile& operator=(const EmscriptenFile&) = delete;

    bool Read(IDataBlob* pData);

    bool Read(void* pData, size_t Size);

    bool Write(const void* pData, size_t Size);

    size_t GetSize();

    size_t GetPos();

    bool SetPos(size_t Offset, FilePosOrigin Origin);

private:
    friend struct EmscriptenFileSystem;

    struct BrowserFile
    {
        EmscriptenBrowserObject Object;
        size_t                  Size = 0;
        size_t                  Pos  = 0;
    };

    explicit EmscriptenFile(const FileOpenAttribs& Attribs);
    EmscriptenFile(const FileOpenAttribs& Attribs, std::in_place_type_t<BrowserFile>);

    std::variant<StandardFile, BrowserFile> m_File;
};

struct EmscriptenFileSystem : public LinuxFileSystem
{
    static EmscriptenFile* OpenFile(const FileOpenAttribs& Attribs);

    static bool FileExists(const FileSystemLocation& Location);
    static bool PathExists(const FileSystemLocation& Location);
    static bool IsDirectory(const FileSystemLocation& Location);

    static bool EnumerateFiles(const FileSystemLocation&                             Directory,
                               bool                                                  IsRecursive,
                               const std::function<bool(const FileSystemLocation&)>& VisitFile);

    /// Returns /app-data, with AppName appended when nonempty, in the virtual filesystem.
    /// Creates the directory if Create is true. By default, files are kept in memory
    /// and do not persist across page reloads.
    static std::string GetLocalAppDataDirectory(const char* AppName = nullptr, bool Create = true);
};

} // namespace Diligent
