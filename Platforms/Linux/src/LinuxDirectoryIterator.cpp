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

#include "../interface/LinuxFileSystem.hpp"

#include <utility>
#include <dirent.h>
#include <sys/stat.h>
#include <cerrno>
#include <cstring>

#include "../../Basic/include/DirectoryTraversal.inl"

namespace Diligent
{
namespace
{

std::string JoinPosixPath(const std::string& Base, const std::string& Name)
{
    if (Base.empty())
        return Name;
    return Base + (Base.back() == '/' ? "" : "/") + Name;
}

class DirectoryCursor
{
public:
    explicit DirectoryCursor(const FileSystemLocation& Directory) :
        m_Directory{Directory.GetPath()}, m_Dir{opendir(m_Directory.c_str())}
    {
        if (!m_Dir)
        {
            const int Error = errno;
            LOG_ERROR_MESSAGE("Failed to open directory ", Directory.GetPath(), ". Error code: ", Error);
            m_HasError = true;
        }
    }

    ~DirectoryCursor()
    {
        if (m_Dir)
            closedir(m_Dir);
    }

    DirectoryIteratorStatus Next(DirectoryEntry& Result)
    {
        if (m_HasError)
            return DirectoryIteratorStatus::Error;
        for (;;)
        {
            errno               = 0;
            const dirent* Entry = readdir(m_Dir);
            if (!Entry)
            {
                const int Code = errno;
                if (Code != 0)
                {
                    LOG_ERROR_MESSAGE("Failed to enumerate directory ", m_Directory, ". Error code: ", Code);
                    return DirectoryIteratorStatus::Error;
                }
                return DirectoryIteratorStatus::End;
            }
            if (strcmp(Entry->d_name, ".") == 0 || strcmp(Entry->d_name, "..") == 0)
                continue;
            bool        IsDirectory = Entry->d_type == DT_DIR;
            bool        IsFile      = Entry->d_type == DT_REG;
            std::string Path        = JoinPosixPath(m_Directory, Entry->d_name);
            if (Entry->d_type == DT_UNKNOWN)
            {
                struct stat Status = {};
                if (lstat(Path.c_str(), &Status) != 0)
                {
                    const int Code = errno;
                    if (Code == ENOENT)
                        continue;
                    LOG_ERROR_MESSAGE("Failed to get file status for ", Path, ". Error code: ", Code);
                    return DirectoryIteratorStatus::EntryError;
                }
                IsDirectory = S_ISDIR(Status.st_mode);
                IsFile      = S_ISREG(Status.st_mode);
            }
            if (!IsDirectory && !IsFile)
                continue;
            Result = {FileSystemLocation::FromNativePath(std::move(Path)), IsDirectory};
            return DirectoryIteratorStatus::Success;
        }
    }

private:
    String m_Directory;
    DIR*   m_Dir      = nullptr;
    bool   m_HasError = false;
};

} // namespace

bool LinuxFileSystem::EnumerateFiles(const FileSystemLocation& Directory, bool IsRecursive, const std::function<bool(const FileSystemLocation&)>& VisitFile)
{
    const auto* Path = Directory.GetPath();
    DEV_CHECK_ERR(Path != nullptr, "LinuxFileSystem::EnumerateFiles requires a filesystem path.");
    if (!Directory)
        return false;
#if PLATFORM_APPLE
    // An enumerated location must not be resolved through the application bundle.
    if (!IsPathAbsolute(Directory.GetPath()))
    {
        auto Current = GetCurrentDirectory();
        if (Current.empty())
            return false;
        return EnumerateDirectoryFiles<DirectoryCursor>(
            FileSystemLocation::FromNativePath(JoinPosixPath(Current, Directory.GetPath())), IsRecursive, VisitFile);
    }
#endif
    return EnumerateDirectoryFiles<DirectoryCursor>(Directory, IsRecursive, VisitFile);
}

} // namespace Diligent
