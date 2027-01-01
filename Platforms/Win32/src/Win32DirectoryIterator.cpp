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

#include "Win32FileSystem.hpp"

#include <cwchar>
#include <utility>

#include "../../Basic/include/DirectoryTraversal.inl"
#include "../include/Win32PathHelper.hpp"

namespace Diligent
{
namespace
{

class DirectoryCursor
{
public:
    explicit DirectoryCursor(const BasicFileSystemLocation& Directory) :
        m_Directory{Directory}
    {
        const std::wstring Pattern = WindowsPathHelper{Directory.GetPath()} / L"*";
        m_Find                     = FindFirstFileW(Pattern.c_str(), &m_Data);
        if (m_Find == INVALID_HANDLE_VALUE)
        {
            const DWORD Code = GetLastError();
            if (Code != ERROR_FILE_NOT_FOUND && Code != ERROR_NO_MORE_FILES)
            {
                LOG_ERROR_MESSAGE("FindFirstFileW failed for ", Directory.GetPath(), ". Error code: ", Code);
                m_HasError = true;
            }
        }
    }

    ~DirectoryCursor()
    {
        if (m_Find != INVALID_HANDLE_VALUE)
            FindClose(m_Find);
    }

    DirectoryIteratorStatus Next(DirectoryEntry& Result)
    {
        if (m_HasError)
            return DirectoryIteratorStatus::Error;
        if (m_Find == INVALID_HANDLE_VALUE)
            return DirectoryIteratorStatus::End;
        for (;;)
        {
            if (!m_IsFirstEntry && !FindNextFileW(m_Find, &m_Data))
            {
                const DWORD Code = GetLastError();
                if (Code != ERROR_NO_MORE_FILES)
                {
                    LOG_ERROR_MESSAGE("FindNextFileW failed for ", m_Directory.GetPath(), ". Error code: ", Code);
                    return DirectoryIteratorStatus::Error;
                }
                return DirectoryIteratorStatus::End;
            }
            m_IsFirstEntry = false;
            if (wcscmp(m_Data.cFileName, L".") == 0 || wcscmp(m_Data.cFileName, L"..") == 0 ||
                (m_Data.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
                continue;
            const String Name = WideToUtf8(m_Data.cFileName);
            if (Name.empty())
            {
                LOG_ERROR_MESSAGE("Failed to convert file name in ", m_Directory.GetPath());
                return DirectoryIteratorStatus::EntryError;
            }
            String Path = BasicFileSystem::JoinPath(m_Directory.GetPath(), Name, BasicFileSystem::WinSlash);
            Result      = {FileSystemLocation::FromNativePath(std::move(Path)),
                      (m_Data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0};
            return DirectoryIteratorStatus::Success;
        }
    }

private:
    BasicFileSystemLocation m_Directory;
    HANDLE                  m_Find         = INVALID_HANDLE_VALUE;
    WIN32_FIND_DATAW        m_Data         = {};
    bool                    m_IsFirstEntry = true;
    bool                    m_HasError     = false;
};

} // namespace

bool WindowsFileSystem::EnumerateFiles(const FileSystemLocation& Directory, bool IsRecursive, const std::function<bool(const FileSystemLocation&)>& VisitFile)
{
    return EnumerateDirectoryFiles<DirectoryCursor>(Directory, IsRecursive, VisitFile);
}

} // namespace Diligent
