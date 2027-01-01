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

#include "EmscriptenFileSystem.hpp"

#include <cstdlib>
#include <memory>
#include <utility>

#include "../../Basic/include/DirectoryTraversal.inl"

namespace Diligent
{

extern "C"
{
    uint32_t OpenBrowserDirectory(uint32_t Directory);
    int32_t  NextBrowserEntry(uint32_t Iterator, uint32_t* Entry, char** Name, int32_t* IsDirectory);
}

namespace
{

class DirectoryCursor
{
public:
    explicit DirectoryCursor(const FileSystemLocation& Directory) :
        m_DirectoryName{Directory.GetDisplayName()},
        m_Iterator{OpenBrowserDirectory(Directory.GetNativeHandle())}
    {}

    DirectoryIteratorStatus Next(DirectoryEntry& Result)
    {
        if (m_Iterator.GetId() == 0)
        {
            LOG_ERROR_MESSAGE("Failed to open directory ", m_DirectoryName);
            return DirectoryIteratorStatus::Error;
        }

        uint32_t      Id          = 0;
        char*         Name        = nullptr;
        int32_t       IsDirectory = 0;
        const int32_t Status      = NextBrowserEntry(m_Iterator.GetId(), &Id, &Name, &IsDirectory);

        std::unique_ptr<char, decltype(&std::free)> EntryName{Name, &std::free};
        if (Status < 0)
        {
            LOG_ERROR_MESSAGE("Failed to enumerate directory ", m_DirectoryName);
            return DirectoryIteratorStatus::Error;
        }
        if (Status == 0)
            return DirectoryIteratorStatus::End;

        auto Object = EmscriptenBrowserObject::Adopt(Id);
        Result      = {FileSystemLocation{std::move(Object), EntryName.get()}, IsDirectory != 0};
        return DirectoryIteratorStatus::Success;
    }

private:
    String                  m_DirectoryName;
    EmscriptenBrowserObject m_Iterator;
};

} // namespace

bool EmscriptenFileSystem::EnumerateFiles(const FileSystemLocation& Directory, bool IsRecursive, const std::function<bool(const FileSystemLocation&)>& VisitFile)
{
    if (!Directory.IsBrowserResource())
        return LinuxFileSystem::EnumerateFiles(Directory, IsRecursive, VisitFile);
    return EnumerateDirectoryFiles<DirectoryCursor>(Directory, IsRecursive, VisitFile);
}

} // namespace Diligent
