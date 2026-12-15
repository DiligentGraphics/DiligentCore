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

#include "EmscriptenFileSystem.hpp"

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>
#include <stddef.h>

#include "DebugUtilities.hpp"

namespace Diligent
{

namespace
{

constexpr size_t BrowserIOChunkSize = 8 * 1024 * 1024;

enum class BrowserResourceType : int32_t
{
    None      = 0,
    File      = 1,
    Directory = 2
};

} // namespace

extern "C"
{
    int32_t  QueryBrowserResource(uint32_t Handle);
    uint32_t OpenBrowserFile(uint32_t Handle, double* Size);
    uint32_t OpenBrowserWritable(uint32_t Handle, int32_t Append, double MaxSize, double* Size);
    int32_t  ReadBrowserFile(uint32_t File, void* Destination, double Offset, double Size, double ChunkSize, double* BytesRead);
    int32_t  WriteBrowserFile(uint32_t Stream, const void* Source, double Offset, double Size, double ChunkSize);
    int32_t  CloseBrowserFile(uint32_t Stream, int32_t Commit);
}

EmscriptenFile::EmscriptenFile(const FileOpenAttribs& Attribs) :
    BasicFile{Attribs},
    m_File{std::in_place_type<StandardFile>, Attribs}
{}

EmscriptenFile::EmscriptenFile(const FileOpenAttribs& Attribs, std::in_place_type_t<BrowserFile>) :
    BasicFile{Attribs},
    m_File{std::in_place_type<BrowserFile>}
{}

EmscriptenFile::~EmscriptenFile()
{
    const auto* File = std::get_if<BrowserFile>(&m_File);
    if (File && File->Object.GetId() != 0 && m_AccessMode != EFileAccessMode::Read)
    {
        if (!CloseBrowserFile(File->Object.GetId(), true))
            LOG_ERROR_MESSAGE("Failed to close file ", GetPath());
    }
}

bool EmscriptenFile::Read(IDataBlob* pData)
{
    if (auto* File = std::get_if<StandardFile>(&m_File))
        return File->Read(pData);

    if (pData == nullptr || m_AccessMode != EFileAccessMode::Read)
        return false;

    pData->Resize(std::get<BrowserFile>(m_File).Size);
    return Read(pData->GetDataPtr(), pData->GetSize());
}

bool EmscriptenFile::Read(void* pData, size_t Size)
{
    if (auto* File = std::get_if<StandardFile>(&m_File))
        return File->Read(pData, Size);

    BrowserFile& File = std::get<BrowserFile>(m_File);
    if (File.Object.GetId() == 0 || m_AccessMode != EFileAccessMode::Read)
        return false;
    if (Size == 0)
        return true;
    VERIFY_EXPR(pData != nullptr);
    if (File.Pos >= File.Size)
        return false;

    const size_t Available        = std::min(Size, File.Size - File.Pos);
    double       BytesRead        = 0;
    const bool   IsReadSuccessful = ReadBrowserFile(File.Object.GetId(), pData, static_cast<double>(File.Pos),
                                                  static_cast<double>(Available), static_cast<double>(BrowserIOChunkSize), &BytesRead) != 0;
    File.Pos += static_cast<size_t>(BytesRead);
    if (!IsReadSuccessful)
    {
        LOG_ERROR_MESSAGE("Failed to read file ", GetPath());
        return false;
    }
    return static_cast<size_t>(BytesRead) == Size;
}

bool EmscriptenFile::Write(const void* pData, size_t Size)
{
    if (auto* File = std::get_if<StandardFile>(&m_File))
        return File->Write(pData, Size);

    BrowserFile& File = std::get<BrowserFile>(m_File);
    if (File.Object.GetId() == 0 || m_AccessMode == EFileAccessMode::Read)
        return false;
    if (Size == 0)
        return true;
    VERIFY_EXPR(pData != nullptr);

    const size_t Offset = m_AccessMode == EFileAccessMode::Append ? File.Size : File.Pos;
    if (Size > std::numeric_limits<size_t>::max() - Offset)
    {
        CloseBrowserFile(File.Object.GetId(), false);
        File.Object.Reset();
        LOG_ERROR_MESSAGE("File size exceeds supported range: ", GetPath());
        return false;
    }

    if (!WriteBrowserFile(File.Object.GetId(), pData,
                          static_cast<double>(Offset), static_cast<double>(Size),
                          static_cast<double>(BrowserIOChunkSize)))
    {
        File.Object.Reset();
        LOG_ERROR_MESSAGE("Failed to write file ", GetPath());
        return false;
    }

    File.Pos  = Offset + Size;
    File.Size = std::max(File.Size, File.Pos);
    return true;
}

size_t EmscriptenFile::GetSize()
{
    if (auto* File = std::get_if<StandardFile>(&m_File))
        return File->GetSize();
    return std::get<BrowserFile>(m_File).Size;
}

size_t EmscriptenFile::GetPos()
{
    if (auto* File = std::get_if<StandardFile>(&m_File))
        return File->GetPos();
    return std::get<BrowserFile>(m_File).Pos;
}

bool EmscriptenFile::SetPos(size_t Offset, FilePosOrigin Origin)
{
    if (auto* File = std::get_if<StandardFile>(&m_File))
        return File->SetPos(Offset, Origin);

    BrowserFile& File = std::get<BrowserFile>(m_File);
    if (File.Object.GetId() == 0)
        return false;

    size_t Base;
    switch (Origin)
    {
        case FilePosOrigin::Start:
            File.Pos = Offset;
            return true;
        case FilePosOrigin::Curr: Base = File.Pos; break;
        case FilePosOrigin::End: Base = File.Size; break;
        default: return false;
    }

    // Relative negative offsets are encoded in size_t by the public SetPos API.
    if (static_cast<ptrdiff_t>(Offset) < 0)
    {
        const size_t Magnitude = size_t{0} - Offset;
        if (Magnitude > Base)
            return false;
        File.Pos = Base - Magnitude;
        return true;
    }
    if (Offset > std::numeric_limits<size_t>::max() - Base)
        return false;
    File.Pos = Base + Offset;
    return true;
}

EmscriptenFile* EmscriptenFileSystem::OpenFile(const FileOpenAttribs& Attribs)
{
    const auto& Location = Attribs.Location;
    if (!Location)
        return nullptr;

    if (!Location.IsBrowserResource())
    {
        try
        {
            return new EmscriptenFile{Attribs};
        }
        catch (const std::runtime_error&)
        {
            return nullptr;
        }
    }

    const EFileAccessMode Mode = Attribs.AccessMode;
    if (Mode != EFileAccessMode::Read && Mode != EFileAccessMode::Overwrite && Mode != EFileAccessMode::Append)
    {
        LOG_ERROR_MESSAGE("Unsupported file access mode");
        return nullptr;
    }

    std::unique_ptr<EmscriptenFile> File{new EmscriptenFile{Attribs, std::in_place_type<EmscriptenFile::BrowserFile>}};

    auto&          Browser = std::get<EmscriptenFile::BrowserFile>(File->m_File);
    double         Size    = 0;
    const double   MaxSize = static_cast<double>(std::numeric_limits<size_t>::max());
    const uint32_t Id      = Location.GetNativeHandle();

    Browser.Object = EmscriptenBrowserObject{Mode == EFileAccessMode::Read ?
                                                 OpenBrowserFile(Id, &Size) :
                                                 OpenBrowserWritable(Id, Mode == EFileAccessMode::Append, MaxSize, &Size)};
    if (Browser.Object.GetId() == 0)
    {
        LOG_ERROR_MESSAGE("Failed to open file ", Location.GetDisplayName());
        return nullptr;
    }
    if (Size > MaxSize)
    {
        LOG_ERROR_MESSAGE("File size exceeds supported range: ", Location.GetDisplayName());
        return nullptr;
    }

    Browser.Size = static_cast<size_t>(Size);
    if (Mode == EFileAccessMode::Append)
        Browser.Pos = Browser.Size;

    return File.release();
}

bool EmscriptenFileSystem::FileExists(const FileSystemLocation& Location)
{
    return Location.IsBrowserResource() ?
        static_cast<BrowserResourceType>(QueryBrowserResource(Location.GetNativeHandle())) == BrowserResourceType::File :
        LinuxFileSystem::FileExists(Location);
}

bool EmscriptenFileSystem::PathExists(const FileSystemLocation& Location)
{
    return Location.IsBrowserResource() ?
        static_cast<BrowserResourceType>(QueryBrowserResource(Location.GetNativeHandle())) != BrowserResourceType::None :
        LinuxFileSystem::PathExists(Location);
}

bool EmscriptenFileSystem::IsDirectory(const FileSystemLocation& Location)
{
    return Location.IsBrowserResource() ?
        static_cast<BrowserResourceType>(QueryBrowserResource(Location.GetNativeHandle())) == BrowserResourceType::Directory :
        LinuxFileSystem::IsDirectory(Location);
}

std::string EmscriptenFileSystem::GetLocalAppDataDirectory(const char* AppName, bool Create)
{
    std::string AppDataDir{"/app-data"};
    if (AppName != nullptr && AppName[0] != '\0')
    {
        AppDataDir += SlashSymbol;
        AppDataDir += AppName;
    }

    if (Create && !PathExists(AppDataDir.c_str()))
        CreateDirectory(AppDataDir.c_str());

    return AppDataDir;
}

} // namespace Diligent
