/*
 *  Copyright 2019-2023 Diligent Graphics LLC
 *  Copyright 2015-2019 Egor Yusov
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

#include "DebugUtilities.hpp"
#include "Errors.hpp"
#include "../../Basic/include/SearchRecursive.inl"

// We can't use namespace Diligent before #including <Windows.h> because Diligent::INTERFACE_ID will conflict with windows InterfaceID
//using namespace Diligent;

// Windows.h defines CreateDirectory and DeleteFile as macros.
// So we need to do some tricks to avoid name mess.

namespace Diligent
{

static bool CreateDirectoryImpl(const Diligent::Char* strPath);

bool WindowsFileSystem::CreateDirectory(const FileSystemLocation& Location)
{
    return CreateDirectoryImpl(Location.GetPath());
}

static void DeleteFileImpl(const Diligent::Char* strPath);

void WindowsFileSystem::DeleteFile(const FileSystemLocation& Location)
{
    DeleteFileImpl(Location.GetPath());
}

static std::string GetCurrentDirectoryImpl();

std::string WindowsFileSystem::GetCurrentDirectory()
{
    return GetCurrentDirectoryImpl();
}

static std::string GetLocalAppDataDirectoryImpl(const char* AppName, bool Create);

std::string WindowsFileSystem::GetLocalAppDataDirectory(const char* AppName, bool Create)
{
    return GetLocalAppDataDirectoryImpl(AppName, Create);
}

} // namespace Diligent

#include <Windows.h>
#include <Shlwapi.h>
#pragma comment(lib, "Shlwapi.lib")
#include <shlobj.h>
#include "../include/Win32PathHelper.hpp"

namespace Diligent
{

WindowsFile::WindowsFile(const FileOpenAttribs& OpenAttribs) :
    StandardFile{OpenAttribs}
{
    VERIFY_EXPR(m_pFile == nullptr);
    const auto ModeStr = GetOpenModeStr();

    const WindowsPathHelper WndPath{m_Path.c_str()};
    for (;;)
    {
        const auto err = WndPath.fopen(&m_pFile, ModeStr.c_str());
        if (err == 0)
        {
            break;
        }
        else if (err == ENFILE || // Too many files open in system
                 err == EMFILE)   // Too many open files
        {
            // No more file descriptors are available: we have to wait
            Sleep(50);
            continue;
        }
        else
        {
            char errstr[128];
            strerror_s(errstr, _countof(errstr), err);
            LOG_ERROR_AND_THROW("Failed to open file ", m_Path.c_str(),
                                "\nThe following error occurred: ", errstr);
        }
    }
}

WindowsFile* WindowsFileSystem::OpenFile(const FileOpenAttribs& OpenAttribs)
{
    WindowsFile* pFile = nullptr;
    try
    {
        pFile = new WindowsFile{OpenAttribs};
    }
    catch (const std::runtime_error& /*err*/)
    {
    }

    return pFile;
}

static DWORD GetPathAttributes(const FileSystemLocation& Location)
{
    return WindowsPathHelper{Location.GetPath()}.GetFileAttributes_();
}

bool WindowsFileSystem::FileExists(const FileSystemLocation& Location)
{
    const DWORD Attributes = GetPathAttributes(Location);
    return Attributes != INVALID_FILE_ATTRIBUTES && (Attributes & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool WindowsFileSystem::PathExists(const FileSystemLocation& Location)
{
    return GetPathAttributes(Location) != INVALID_FILE_ATTRIBUTES;
}

bool WindowsFileSystem::IsDirectory(const FileSystemLocation& Location)
{
    const DWORD Attributes = GetPathAttributes(Location);
    if (Attributes == INVALID_FILE_ATTRIBUTES)
    {
        LOG_WARNING_MESSAGE("Path '", Location.GetDisplayName(), "' does not exist. Use PathExists function to check if path exists.");
        return false;
    }
    return (Attributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

static bool CreateDirectoryImpl(const Char* strPath)
{
    if (strPath[0] == '\0')
    {
        UNEXPECTED("Path must not be null or empty");
        return false;
    }

    // Test all parent directories
    std::string            DirectoryPath = strPath;
    std::string::size_type SlashPos      = std::wstring::npos;
    const auto             SlashSym      = WindowsFileSystem::SlashSymbol;
    WindowsFileSystem::CorrectSlashes(DirectoryPath);

    do
    {
        SlashPos = DirectoryPath.find(SlashSym, (SlashPos != std::string::npos) ? SlashPos + 1 : 0);

        std::string ParentDirPath = (SlashPos != std::wstring::npos) ? DirectoryPath.substr(0, SlashPos) : DirectoryPath;
        if (ParentDirPath.back() == ':')
            continue; // Skip drive letters such as "C:"

        const WindowsPathHelper ParentDir{ParentDirPath};
        if (!ParentDir.PathFileExists_())
        {
            // If there is no directory, create it
            if (!ParentDir.CreateDirectory_())
            {
                // If multiple threads are trying to create the same directory, it is possible
                // that the directory has been created by another thread, which is OK.
                if (GetLastError() != ERROR_ALREADY_EXISTS)
                    return false;

                if ((ParentDir.GetFileAttributes_() & FILE_ATTRIBUTE_DIRECTORY) == 0)
                    return false;
            }
        }
    } while (SlashPos != std::string::npos);

    return true;
}

template <typename CharType>
inline bool IsDot(const CharType Name[])
{
    return Name[0] == CharType{'.'} && Name[1] == 0;
}
template <typename CharType>
inline bool IsDblDot(const CharType Name[])
{
    return Name[0] == CharType{'.'} && Name[1] == CharType{'.'} && Name[2] == 0;
}

void WindowsFileSystem::ClearDirectory(const FileSystemLocation& Location, bool Recursive)
{
    // Find the first file in the directory.
    WindowsPathHelper Directory{Location.GetPath()};

    const auto SearchPattern = Directory / L"*";

    WIN32_FIND_DATAW ffd   = {};
    const auto       hFind = FindFirstFileW(SearchPattern.c_str(), &ffd);

    if (INVALID_HANDLE_VALUE == hFind)
    {
        LOG_ERROR_MESSAGE("FindFirstFile failed with error code ", GetLastError());
        return;
    }

    // List all the files in the directory
    do
    {
        const String Name = WideToUtf8(ffd.cFileName);
        if (Name.empty())
            continue;

        if (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
        {
            if (Recursive)
            {
                // Skip '.' and '..'
                if (!IsDot(ffd.cFileName) && !IsDblDot(ffd.cFileName))
                {
                    auto SubDirName = Directory / Name;
                    ClearDirectory(SubDirName.c_str(), Recursive);

                    if (!WindowsPathHelper{SubDirName}.RemoveDirectory_())
                    {
                        LOG_ERROR_MESSAGE("Failed to remove directory '", SubDirName, "'. Error code: ", GetLastError());
                    }
                }
            }
        }
        else
        {
            auto FileName = Directory / Name;
            DeleteFileImpl(FileName.c_str());
        }
    } while (FindNextFileW(hFind, &ffd) != 0);

    FindClose(hFind);
}


static void DeleteFileImpl(const Char* strPath)
{
    const WindowsPathHelper WndPath{strPath};
    if (!WndPath.SetFileAttributes_(FILE_ATTRIBUTE_NORMAL))
    {
        LOG_WARNING_MESSAGE("Failed to set FILE_ATTRIBUTE_NORMAL for file '", strPath, "'. Error code: ", GetLastError());
    }

    if (!WndPath.DeleteFile_())
    {
        LOG_ERROR_MESSAGE("Failed to delete file '", strPath, "'. Error code: ", GetLastError());
    }
}

void WindowsFileSystem::DeleteDirectory(const FileSystemLocation& Location)
{
    ClearDirectory(Location, true);

    const WindowsPathHelper WndPath{Location.GetPath()};
    if (!WndPath.RemoveDirectory_())
    {
        LOG_ERROR_MESSAGE("Failed to remove directory '", Location.GetDisplayName(), "'. Error code: ", GetLastError());
    }
}


void WindowsFileSystem::SetWorkingDirectory(const Char* strWorkingDir)
{
    WindowsPathHelper::SetWorkingDirectory(strWorkingDir);
}

WindowsFileSystem::SearchFilesResult WindowsFileSystem::Search(const Char* SearchPattern)
{
    SearchFilesResult SearchRes;

    WIN32_FIND_DATAA ffd;
    // Find the first file in the directory.
    auto hFind = FindFirstFileA(SearchPattern, &ffd);

    if (INVALID_HANDLE_VALUE == hFind)
    {
        return SearchRes;
    }

    // List all the files in the directory
    do
    {
        // Skip '.' and '..' that add no value
        if (IsDot(ffd.cFileName) || IsDblDot(ffd.cFileName))
            continue;

        SearchRes.emplace_back(FindFileData{ffd.cFileName, (ffd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    } while (FindNextFileA(hFind, &ffd) != 0);

    auto dwError = GetLastError();
    if (dwError != ERROR_NO_MORE_FILES)
    {
        //ErrorHandler(TEXT("FindFirstFile"));
    }

    FindClose(hFind);

    return SearchRes;
}

WindowsFileSystem::SearchFilesResult WindowsFileSystem::SearchRecursive(const FileSystemLocation& Directory, const Char* SearchPattern)
{
    return Diligent::SearchRecursive<WindowsFileSystem>(Directory.GetPath(), SearchPattern);
}

std::string GetCurrentDirectoryImpl()
{
    return WindowsPathHelper::GetCurrentDirectory_();
}


std::string GetLocalAppDataDirectoryImpl(const char* AppName, bool Create)
{
    std::string AppDataDir;
    PWSTR       Path = nullptr;
    auto        hr   = SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, NULL, &Path);
    if (SUCCEEDED(hr))
    {
        VERIFY_EXPR(Path != nullptr);
        AppDataDir = Path != nullptr ? WideToUtf8(Path) : String{};
        if (AppDataDir.empty())
        {
            CoTaskMemFree(Path);
            return {};
        }
        if (!WindowsFileSystem::IsSlash(AppDataDir.back()))
            AppDataDir.push_back(WindowsFileSystem::SlashSymbol);

        if (AppName != nullptr)
        {
            AppDataDir.append(AppName);
        }
        else
        {
            wchar_t     ExeFilePath[MAX_PATH];
            const DWORD Length = GetModuleFileNameW(nullptr, ExeFilePath, MAX_PATH);
            if (Length > 0 && Length < MAX_PATH)
            {
                std::string FileName;
                WindowsFileSystem::GetPathComponents(WideToUtf8({ExeFilePath, Length}), nullptr, &FileName);
                // Remove extension
                auto DotPos = FileName.find_last_of('.');
                if (DotPos != std::string::npos)
                    FileName.resize(DotPos);
                AppDataDir.append(FileName);
            }
        }
        if (Create && !WindowsFileSystem::PathExists(AppDataDir.c_str()))
            CreateDirectoryImpl(AppDataDir.c_str());
    }

    if (Path != nullptr)
    {
        CoTaskMemFree(Path);
    }

    return AppDataDir;
}

} // namespace Diligent
