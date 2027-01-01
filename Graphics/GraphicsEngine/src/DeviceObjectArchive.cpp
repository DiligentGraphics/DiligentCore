/*
 *  Copyright 2019-2027 Diligent Graphics LLC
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

#include "DeviceObjectArchive.hpp"

#include <algorithm>
#include <sstream>

#include <lz4.h>
#include <lz4hc.h>

#include "Shader.h"
#include "EngineMemory.h"
#include "DataBlobImpl.hpp"
#include "PSOSerializer.hpp"

namespace Diligent
{

DeviceObjectArchive::DeviceType RenderDeviceTypeToArchiveDeviceType(RENDER_DEVICE_TYPE Type)
{
    static_assert(RENDER_DEVICE_TYPE_COUNT == 8, "Did you add a new render device type? Please handle it here.");
    switch (Type)
    {
            // clang-format off
        case RENDER_DEVICE_TYPE_D3D11:  return DeviceObjectArchive::DeviceType::Direct3D11;
        case RENDER_DEVICE_TYPE_D3D12:  return DeviceObjectArchive::DeviceType::Direct3D12;
        case RENDER_DEVICE_TYPE_GL:     return DeviceObjectArchive::DeviceType::OpenGL;
        case RENDER_DEVICE_TYPE_GLES:   return DeviceObjectArchive::DeviceType::OpenGL;
        case RENDER_DEVICE_TYPE_VULKAN: return DeviceObjectArchive::DeviceType::Vulkan;
#if PLATFORM_MACOS
        case RENDER_DEVICE_TYPE_METAL:  return DeviceObjectArchive::DeviceType::Metal_MacOS;
#elif PLATFORM_IOS || PLATFORM_TVOS || PLATFORM_VISIONOS
        case RENDER_DEVICE_TYPE_METAL:  return DeviceObjectArchive::DeviceType::Metal_iOS;
#endif
        case RENDER_DEVICE_TYPE_WEBGPU:
            return DeviceObjectArchive::DeviceType::WebGPU;

        // clang-format on
        default:
            UNEXPECTED("Unexpected device type");
            return DeviceObjectArchive::DeviceType::Count;
    }
}

DeviceObjectArchive::ArchiveHeader::ArchiveHeader() noexcept
{
#ifdef DILIGENT_CORE_COMMIT_HASH
    GitHash = DILIGENT_CORE_COMMIT_HASH;
#endif
}

namespace
{

template <SerializerMode Mode>
struct ArchiveSerializer
{
    Serializer<Mode>& Ser;

    template <typename T>
    using ConstQual = typename Serializer<Mode>::template ConstQual<T>;

    using ArchiveHeader = DeviceObjectArchive::ArchiveHeader;
    using ResourceData  = DeviceObjectArchive::ResourceData;
    using ShadersVector = std::vector<DeviceObjectArchive::ShaderData>;

    bool SerializeHeader(ConstQual<ArchiveHeader>& Header) const
    {
        ASSERT_SIZEOF64(Header, 24, "Please handle new members here");
        // NB: this must match header deserialization in DeviceObjectArchive::Deserialize
        return Ser(Header.MagicNumber, Header.Version, Header.APIVersion, Header.ContentVersion, Header.GitHash);
    }

    bool SerializeResourceData(ConstQual<ResourceData>& ResData) const
    {
        if (!Ser.Serialize(ResData.Common))
            return true;

        for (auto& DevData : ResData.DeviceSpecific)
        {
            if (!Ser.Serialize(DevData))
                return false;
        }

        return true;
    }

    bool SerializeShaders(ConstQual<ShadersVector>& Shaders) const
    {
        Uint32 NumShaders = static_cast<Uint32>(Shaders.size());
        if (!Ser(NumShaders))
            return false;

        if constexpr (Mode == SerializerMode::Read)
        {
            Shaders.resize(NumShaders);
        }

        for (auto& Shader : Shaders)
        {
            if (!Ser(Shader.UncompressedSize) || !Ser.Serialize(Shader.Data))
                return false;
        }
        return true;
    }
};

// Read the stored source or bytecode as a view into the record, without decompressing it.
bool ReadShaderRecord(const DeviceObjectArchive::ShaderData& Shader, ShaderCreateInfo& CI)
{
    // SerializeCI only populates the active payload pointer. CI may be reused across shaders.
    CI.Source   = nullptr;
    CI.ByteCode = nullptr;
    Serializer<SerializerMode::Read> Reader{Shader.Data};
    return ShaderSerializer<SerializerMode::Read>::SerializeCI(Reader, CI) && Reader.IsEnded();
}

bool AccumulateShaderStats(const std::vector<DeviceObjectArchive::ShaderData>& Shaders, ArchiveStats& Stats)
{
    for (const DeviceObjectArchive::ShaderData& Shader : Shaders)
    {
        ShaderCreateInfo CI;
        if (!ReadShaderRecord(Shader, CI))
            return false;

        const size_t        Size         = CI.ByteCode != nullptr ? CI.ByteCodeSize : CI.SourceLength;
        const bool          IsCompressed = Shader.UncompressedSize != 0;
        ArchiveShaderStats& Group        = IsCompressed ? Stats.CompressedShaders : Stats.UncompressedShaders;
        ++Group.NumShaders;
        Group.DataSize += Size;
        Stats.OriginalShaderDataSize += IsCompressed ? Shader.UncompressedSize : Size;
    }
    return true;
}

bool CompressShader(const DeviceObjectArchive::ShaderData& Shader,
                    ARCHIVE_COMPRESSION_MODE               Mode,
                    std::vector<char>&                     Scratch,
                    DeviceObjectArchive::ShaderData&       Result)
{
    // Borrow the original record if it is already compressed or would not shrink.
    Result.Data             = SerializedData{Shader.Data.Ptr(), Shader.Data.Size()};
    Result.UncompressedSize = Shader.UncompressedSize;
    if (Shader.UncompressedSize != 0)
        return true;

    ShaderCreateInfo CI;
    if (!ReadShaderRecord(Shader, CI))
        return false;

    const bool   IsBytecode = CI.ByteCode != nullptr;
    const size_t Size       = IsBytecode ? CI.ByteCodeSize : CI.SourceLength;
    if (Size == 0 || Size > LZ4_MAX_INPUT_SIZE)
        return true;

    const char* const pData   = IsBytecode ? static_cast<const char*>(CI.ByteCode) : CI.Source;
    const int         SrcSize = static_cast<int>(Size);
    const int         Bound   = LZ4_compressBound(SrcSize);
    if (Scratch.size() < static_cast<size_t>(Bound))
    {
        Scratch.resize(Bound);
    }

    const int CompressedSize = Mode == ARCHIVE_COMPRESSION_MODE_HIGH ?
        LZ4_compress_HC(pData, Scratch.data(), SrcSize, Bound, LZ4HC_CLEVEL_DEFAULT) :
        LZ4_compress_default(pData, Scratch.data(), SrcSize, Bound);
    if (CompressedSize <= 0 || CompressedSize >= SrcSize)
        return true;

    if (IsBytecode)
    {
        CI.ByteCode     = Scratch.data();
        CI.ByteCodeSize = CompressedSize;
    }
    else
    {
        CI.Source       = Scratch.data();
        CI.SourceLength = CompressedSize;
    }

    Serializer<SerializerMode::Measure> Measurer;
    if (!ShaderSerializer<SerializerMode::Measure>::SerializeCI(Measurer, CI))
        return false;

    Result.Data             = Measurer.AllocateData(GetRawAllocator());
    Result.UncompressedSize = static_cast<Uint32>(Size);
    Serializer<SerializerMode::Write> Writer{Result.Data};
    return ShaderSerializer<SerializerMode::Write>::SerializeCI(Writer, CI) && Writer.IsEnded();
}

} // namespace

DeviceObjectArchive::DeviceObjectArchive(Uint32 ContentVersion) noexcept :
    m_ContentVersion{ContentVersion}
{
}

void DeviceObjectArchive::Clear() noexcept
{
    m_NamedResources.clear();
    m_DeviceShaders = {};
    m_pArchiveData.Release();
    m_ContentVersion = 0;
}


bool DeviceObjectArchive::Deserialize(const CreateInfo& CI) noexcept
{
    Clear();

#define CHECK_ARCHIVE(Expr, ...)            \
    do                                      \
    {                                       \
        if (!(Expr))                        \
        {                                   \
            LOG_ERROR_MESSAGE(__VA_ARGS__); \
            Clear();                        \
            return false;                   \
        }                                   \
    } while (false)

    CHECK_ARCHIVE(CI.pData != nullptr, "pData must not be null");

    m_pArchiveData = CI.MakeCopy ?
        DataBlobImpl::MakeCopy(CI.pData) :
        const_cast<IDataBlob*>(CI.pData); // Need to remove const for AddRef/Release

    Serializer<SerializerMode::Read> Reader{
        SerializedData{
            const_cast<void*>(m_pArchiveData->GetConstDataPtr()),
            m_pArchiveData->GetSize(),
        },
    };
    ArchiveSerializer<SerializerMode::Read> ArchiveReader{Reader};

    // NB: this must match header serialization in DeviceObjectArchive::SerializeHeader
    ArchiveHeader Header;
    ASSERT_SIZEOF64(Header, 24, "Please handle new members here");
    CHECK_ARCHIVE(ArchiveReader.Ser(Header.MagicNumber), "Failed to read device object archive header magic number.");

    CHECK_ARCHIVE(Header.MagicNumber == HeaderMagicNumber, "Invalid device object archive header.");

    CHECK_ARCHIVE(ArchiveReader.Ser(Header.Version), "Failed to read device object archive version.");

    CHECK_ARCHIVE(Header.Version == ArchiveVersion, "Unsupported device object archive version: ", Header.Version, ". Expected version: ", Uint32{ArchiveVersion});

    CHECK_ARCHIVE(ArchiveReader.Ser(Header.APIVersion), "Failed to read Diligent API version.");

    CHECK_ARCHIVE(ArchiveReader.Ser(Header.ContentVersion), "Failed to read device object archive content version.");

    CHECK_ARCHIVE(CI.ContentVersion == CreateInfo{}.ContentVersion || Header.ContentVersion == CI.ContentVersion,
                  "Invalid archive content version: ", Header.ContentVersion, ". Expected version: ", CI.ContentVersion);
    m_ContentVersion = Header.ContentVersion;

    CHECK_ARCHIVE(ArchiveReader.Ser(Header.GitHash), "Failed to read Git Hash.");

    Uint32 NumResources = 0;
    CHECK_ARCHIVE(Reader(NumResources), "Failed to read the number of named resources in the device object archive.");

    for (Uint32 res = 0; res < NumResources; ++res)
    {
        const char*  Name    = nullptr;
        ResourceType ResType = ResourceType::Undefined;
        CHECK_ARCHIVE(Reader(ResType, Name), "Failed to read the type and name of resource ", res, "/", NumResources, '.');
        VERIFY_EXPR(Name != nullptr);

        // No need to make the name copy as we keep the source data blob alive.
        constexpr bool MakeNameCopy = false;
        ResourceData&  ResData      = m_NamedResources[NamedResourceKey{ResType, Name, MakeNameCopy}];

        CHECK_ARCHIVE(ArchiveReader.SerializeResourceData(ResData), "Failed to read data of resource '", Name, "'.");
    }

    for (std::vector<ShaderData>& Shaders : m_DeviceShaders)
    {
        CHECK_ARCHIVE(ArchiveReader.SerializeShaders(Shaders), "Failed to read shader data from the device object archive.");
    }
#undef CHECK_ARCHIVE

    return true;
}

void DeviceObjectArchive::Serialize(IDataBlob** ppDataBlob, ARCHIVE_COMPRESSION_MODE CompressionMode) const
{
    if (ppDataBlob == nullptr)
    {
        DEV_ERROR("Pointer to the data blob object must not be null");
        return;
    }
    DEV_CHECK_ERR(*ppDataBlob == nullptr, "Data blob object must be null");

    if (CompressionMode > ARCHIVE_COMPRESSION_MODE_HIGH)
    {
        LOG_ERROR_MESSAGE("Invalid archive compression mode.");
        return;
    }

    // Both serialization passes use the same records. Compress each unique shader
    // once per export and borrow the original bytes for records that did not shrink.
    decltype(m_DeviceShaders) CompressedShaders;
    if (CompressionMode != ARCHIVE_COMPRESSION_MODE_NONE)
    {
        std::vector<char> Scratch;
        for (size_t Dev = 0; Dev < m_DeviceShaders.size(); ++Dev)
        {
            std::vector<ShaderData>& DstShaders = CompressedShaders[Dev];
            DstShaders.reserve(m_DeviceShaders[Dev].size());
            for (const ShaderData& Shader : m_DeviceShaders[Dev])
            {
                if (!CompressShader(Shader, CompressionMode, Scratch, DstShaders.emplace_back()))
                {
                    LOG_ERROR_MESSAGE("Failed to serialize shader for archive compression.");
                    return;
                }
            }
        }
    }

    const auto& DeviceShaders = CompressionMode == ARCHIVE_COMPRESSION_MODE_NONE ? m_DeviceShaders : CompressedShaders;
    auto        SerializeThis = [this, &DeviceShaders](auto& Ser) {
        constexpr auto SerMode    = std::remove_reference<decltype(Ser)>::type::GetMode();
        const auto     ArchiveSer = ArchiveSerializer<SerMode>{Ser};

        ArchiveHeader Header;
        Header.ContentVersion = m_ContentVersion;

        auto res = ArchiveSer.SerializeHeader(Header);
        VERIFY(res, "Failed to serialize header");

        Uint32 NumResources = StaticCast<Uint32>(m_NamedResources.size());
        res                 = Ser(NumResources);
        VERIFY(res, "Failed to serialize the number of resources");

        for (const auto& res_it : m_NamedResources)
        {
            const char*        Name    = res_it.first.GetName();
            const ResourceType ResType = res_it.first.GetType();

            res = Ser(ResType, Name);
            VERIFY(res, "Failed to serialize resource type and name");

            res = ArchiveSer.SerializeResourceData(res_it.second);
            VERIFY(res, "Failed to serialize resource data");
        }

        for (const std::vector<ShaderData>& Shaders : DeviceShaders)
        {
            res = ArchiveSer.SerializeShaders(Shaders);
            VERIFY(res, "Failed to serialize shaders");
        }
    };

    Serializer<SerializerMode::Measure> Measurer;
    SerializeThis(Measurer);

    RefCntAutoPtr<DataBlobImpl> pDataBlob = DataBlobImpl::Create(Measurer.GetSize());

    Serializer<SerializerMode::Write> Writer{SerializedData{pDataBlob->GetDataPtr(), pDataBlob->GetSize()}};
    SerializeThis(Writer);
    VERIFY_EXPR(Writer.IsEnded());

    *ppDataBlob = pDataBlob.Detach();
}


namespace
{

const char* ArchiveDeviceTypeToString(Uint32 dev)
{
    using DeviceType = DeviceObjectArchive::DeviceType;
    static_assert(static_cast<Uint32>(DeviceType::Count) == 7, "Please handle the new archive device type below");
    switch (static_cast<DeviceType>(dev))
    {
            // clang-format off
        case DeviceType::OpenGL:      return "OpenGL";
        case DeviceType::Direct3D11:  return "Direct3D11";
        case DeviceType::Direct3D12:  return "Direct3D12";
        case DeviceType::Vulkan:      return "Vulkan";
        case DeviceType::Metal_MacOS: return "Metal for macOS";
        case DeviceType::Metal_iOS:   return "Metal for iOS";
        case DeviceType::WebGPU:      return "WebGPU";
        // clang-format on
        default:
            UNEXPECTED("Unexpected device type");
            return "unknown";
    }
}

const char* ResourceTypeToString(DeviceObjectArchive::ResourceType Type)
{
    using ResourceType = DeviceObjectArchive::ResourceType;
    static_assert(static_cast<size_t>(ResourceType::Count) == 8, "Please handle the new chunk type below");
    switch (Type)
    {
            // clang-format off
        case ResourceType::Undefined:          return "Undefined";
        case ResourceType::StandaloneShader:   return "Standalone Shaders";
        case ResourceType::ResourceSignature:  return "Resource Signatures";
        case ResourceType::GraphicsPipeline:   return "Graphics Pipelines";
        case ResourceType::ComputePipeline:    return "Compute Pipelines";
        case ResourceType::RayTracingPipeline: return "Ray-Tracing Pipelines";
        case ResourceType::TilePipeline:       return "Tile Pipelines";
        case ResourceType::RenderPass:         return "Render Passes";
        // clang-format on
        default:
            UNEXPECTED("Unexpected chunk type");
            return "";
    }
}

} // namespace


DeviceObjectArchive::DeviceObjectArchive(const CreateInfo& CI) noexcept(false)
{
    if (!Deserialize(CI))
    {
        LOG_ERROR_AND_THROW("Failed to deserialize device object archive");
    }
}

const SerializedData& DeviceObjectArchive::GetDeviceSpecificData(ResourceType Type,
                                                                 const char*  Name,
                                                                 DeviceType   DevType) const noexcept
{
    auto it = m_NamedResources.find(NamedResourceKey{Type, Name});
    if (it == m_NamedResources.end())
    {
        LOG_ERROR_MESSAGE("Resource '", Name, "' is not present in the archive");
        static const SerializedData NullData;
        return NullData;
    }
    VERIFY_EXPR(SafeStrEqual(Name, it->first.GetName()));
    return it->second.DeviceSpecific[static_cast<size_t>(DevType)];
}

bool DeviceObjectArchive::GetShaderCreateInfo(DeviceType Type, size_t Idx, ShaderCreateInfo& CI, SerializedData& DecompressionBuffer) const
{
    const std::vector<ShaderData>& Shaders = m_DeviceShaders[static_cast<size_t>(Type)];
    if (Idx >= Shaders.size() || !Shaders[Idx].Data)
        return false;

    if (!ReadShaderRecord(Shaders[Idx], CI))
    {
        LOG_ERROR_MESSAGE("Failed to deserialize shader create info. Archive file may be corrupted or invalid.");
        return false;
    }

    const Uint32 UncompressedSize = Shaders[Idx].UncompressedSize;
    if (UncompressedSize == 0)
        return true;

    const bool        IsBytecode = CI.ByteCode != nullptr;
    const char* const pData      = IsBytecode ? static_cast<const char*>(CI.ByteCode) : CI.Source;
    const size_t      Size       = IsBytecode ? CI.ByteCodeSize : CI.SourceLength;
    // LZ4 encodes at most 255 bytes per length extension byte. Reject impossible
    // sizes before allocating a buffer based on the archive's declared size.
    if (UncompressedSize > LZ4_MAX_INPUT_SIZE || Size >= UncompressedSize || UncompressedSize > Uint64{255} * Size)
    {
        LOG_ERROR_MESSAGE("Invalid compressed shader size.");
        return false;
    }

    if (DecompressionBuffer.Size() < UncompressedSize)
    {
        DecompressionBuffer = SerializedData{UncompressedSize, GetRawAllocator()};
    }

    const int DecodedSize = LZ4_decompress_safe(pData, DecompressionBuffer.Ptr<char>(), static_cast<int>(Size), static_cast<int>(UncompressedSize));
    if (DecodedSize != static_cast<int>(UncompressedSize))
    {
        LOG_ERROR_MESSAGE("Failed to decompress shader. Archive file may be corrupted or invalid.");
        return false;
    }

    if (IsBytecode)
    {
        CI.ByteCode     = DecompressionBuffer.Ptr();
        CI.ByteCodeSize = UncompressedSize;
    }
    else
    {
        CI.Source       = DecompressionBuffer.Ptr<char>();
        CI.SourceLength = UncompressedSize;
    }
    return true;
}

bool DeviceObjectArchive::GetStats(ArchiveStats& Stats, DeviceMask Devices) const
{
    ArchiveStats Result;
    Result.ArchiveSize = m_pArchiveData ? m_pArchiveData->GetSize() : 0;

    static_assert(static_cast<size_t>(ResourceType::Count) == 8, "Please handle the new resource type below");
    for (const auto& Res : m_NamedResources)
    {
        switch (Res.first.GetType())
        {
                // clang-format off
            case ResourceType::StandaloneShader:   ++Result.NumStandaloneShaders;   break;
            case ResourceType::ResourceSignature:  ++Result.NumResourceSignatures;  break;
            case ResourceType::GraphicsPipeline:   ++Result.NumGraphicsPipelines;   break;
            case ResourceType::ComputePipeline:    ++Result.NumComputePipelines;    break;
            case ResourceType::RayTracingPipeline: ++Result.NumRayTracingPipelines; break;
            case ResourceType::TilePipeline:       ++Result.NumTilePipelines;       break;
            case ResourceType::RenderPass:         ++Result.NumRenderPasses;        break;
                // clang-format on
            default:
                return false;
        }
    }

    for (size_t Dev = 0; Dev < Devices.size(); ++Dev)
    {
        if (Devices[Dev] && !AccumulateShaderStats(m_DeviceShaders[Dev], Result))
            return false;
    }

    Stats = Result;
    return true;
}

std::string DeviceObjectArchive::ToString() const
{
    std::stringstream Output;
    Output << "Archive contents:\n";

    constexpr char SeparatorLine[] = "------------------\n";
    constexpr char Ident1[]        = "  ";
    constexpr char Ident2[]        = "    ";

    // Print header
    {
        Output << "Header\n"
               << Ident1 << "Archive version: " << ArchiveVersion << '\n'
               << Ident1 << "Content version: " << m_ContentVersion << '\n';
    }

    constexpr char CommonDataName[] = "Common";

    auto GetNumFieldWidth = [](auto Number) //
    {
        size_t Width = 1;
        for (; Number >= 10; Number /= 10)
            ++Width;
        return Width;
    };

    // Print resources, e.g.:
    //
    //   ------------------
    //   Resource Signatures (1)
    //     Test PRS
    //       Common     1015 bytes
    //       OpenGL      729 bytes
    //       Direct3D11  384 bytes
    //       Direct3D12  504 bytes
    //       Vulkan      881 bytes
    {
        std::array<std::vector<std::reference_wrapper<const decltype(m_NamedResources)::value_type>>, static_cast<size_t>(ResourceType::Count)> ResourcesByType;
        for (const auto& it : m_NamedResources)
        {
            ResourcesByType[static_cast<size_t>(it.first.GetType())].emplace_back(it);
        }

        for (const auto& Resources : ResourcesByType)
        {
            if (Resources.empty())
                continue;

            const ResourceType ResType = Resources.front().get().first.GetType();
            Output << SeparatorLine
                   << ResourceTypeToString(ResType) << " (" << Resources.size() << ")\n";
            // ------------------
            // Resource Signatures (1)

            for (const auto& res_ref : Resources)
            {
                const auto& it = res_ref.get();
                Output << Ident1 << it.first.GetName() << '\n';
                // ..Test PRS

                const ResourceData& Res = it.second;

                size_t MaxSize       = Res.Common.Size();
                size_t MaxDevNameLen = strlen(CommonDataName);
                for (Uint32 i = 0; i < Res.DeviceSpecific.size(); ++i)
                {
                    const size_t DevDataSize = Res.DeviceSpecific[i].Size();

                    MaxSize = std::max(MaxSize, DevDataSize);
                    if (DevDataSize != 0)
                        MaxDevNameLen = std::max(MaxDevNameLen, strlen(ArchiveDeviceTypeToString(i)));
                }
                const size_t SizeFieldW = GetNumFieldWidth(MaxSize);

                Output << Ident2 << std::setw(static_cast<int>(MaxDevNameLen)) << std::left << CommonDataName << ' '
                       << std::setw(static_cast<int>(SizeFieldW)) << std::right << Res.Common.Size() << " bytes\n";
                // ....Common     1015 bytes

                for (Uint32 i = 0; i < Res.DeviceSpecific.size(); ++i)
                {
                    const size_t DevDataSize = Res.DeviceSpecific[i].Size();
                    if (DevDataSize > 0)
                    {
                        Output << Ident2 << std::setw(static_cast<int>(MaxDevNameLen)) << std::left << ArchiveDeviceTypeToString(i) << ' '
                               << std::setw(static_cast<int>(SizeFieldW)) << std::right << DevDataSize << " bytes\n";
                        // ....OpenGL      729 bytes
                    }
                }
            }
        }
    }

    // Print shaders, e.g.
    //
    //   ------------------
    //   Shaders
    //     OpenGL(2)
    //       [0] 'Test VS' 4020 bytes
    //       [1] 'Test PS' 4020 bytes
    //     Vulkan(2)
    //       [0] 'Test VS' 8364 bytes
    //       [1] 'Test PS' 7380 bytes
    {
        bool HasShaders = false;
        for (const std::vector<ShaderData>& Shaders : m_DeviceShaders)
        {
            if (!Shaders.empty())
                HasShaders = true;
        }

        if (HasShaders)
        {
            Output << SeparatorLine
                   << "Compiled Shaders\n";
            // ------------------
            // Compiled Shaders

            for (Uint32 dev = 0; dev < m_DeviceShaders.size(); ++dev)
            {
                const std::vector<ShaderData>& Shaders = m_DeviceShaders[dev];
                if (Shaders.empty())
                    continue;
                Output << Ident1 << ArchiveDeviceTypeToString(dev) << '(' << Shaders.size() << ")\n";
                // ..OpenGL(2)

                std::vector<std::string> ShaderNames;
                ShaderNames.reserve(Shaders.size());

                size_t MaxSize    = 0;
                size_t MaxNameLen = 0;
                for (const ShaderData& Shader : Shaders)
                {
                    MaxSize = std::max(MaxSize, Shader.Data.Size());

                    ShaderCreateInfo ShaderCI;
                    if (ReadShaderRecord(Shader, ShaderCI))
                    {
                        ShaderNames.emplace_back(std::string{'\''} + ShaderCI.Desc.Name + '\'');
                    }
                    else
                    {
                        ShaderNames.emplace_back("<Deserialization error>");
                    }
                    MaxNameLen = std::max(MaxNameLen, ShaderNames.back().size());
                }

                const size_t IdxFieldW  = GetNumFieldWidth(Shaders.size());
                const size_t SizeFieldW = GetNumFieldWidth(MaxSize);
                for (Uint32 idx = 0; idx < Shaders.size(); ++idx)
                {
                    Output << Ident2 << '[' << std::setw(static_cast<int>(IdxFieldW)) << std::right << idx << "] "
                           << std::setw(static_cast<int>(MaxNameLen)) << std::left << ShaderNames[idx] << ' '
                           << std::setw(static_cast<int>(SizeFieldW)) << std::right << Shaders[idx].Data.Size() << " bytes\n";
                    // ....[0] 'Test VS' 4020 bytes
                }
            }
        }
    }

    return Output.str();
}


void DeviceObjectArchive::RemoveDeviceData(DeviceType Dev) noexcept(false)
{
    for (auto& res_it : m_NamedResources)
        res_it.second.DeviceSpecific[static_cast<size_t>(Dev)] = {};

    m_DeviceShaders[static_cast<size_t>(Dev)].clear();
}

void DeviceObjectArchive::AppendDeviceData(const DeviceObjectArchive& Src, DeviceType Dev) noexcept(false)
{
    IMemoryAllocator& Allocator = GetRawAllocator();
    for (auto& dst_res_it : m_NamedResources)
    {
        SerializedData& DstData = dst_res_it.second.DeviceSpecific[static_cast<size_t>(Dev)];
        // Clear dst device data to make sure we don't have invalid shader indices
        DstData = {};

        auto src_res_it = Src.m_NamedResources.find(dst_res_it.first);
        if (src_res_it == Src.m_NamedResources.end())
            continue;

        const SerializedData& SrcData{src_res_it->second.DeviceSpecific[static_cast<size_t>(Dev)]};
        // Always copy src data even if it is empty
        DstData = SrcData.MakeCopy(Allocator);
    }

    // Copy all shaders to make sure PSO shader indices are correct
    const auto& SrcShaders = Src.m_DeviceShaders[static_cast<size_t>(Dev)];
    auto&       DstShaders = m_DeviceShaders[static_cast<size_t>(Dev)];
    DstShaders.clear();
    for (const ShaderData& SrcShader : SrcShaders)
    {
        DstShaders.emplace_back(SrcShader.MakeCopy(Allocator));
    }
}

namespace
{

struct ShaderReferences
{
    SerializedData&                       DeviceData;
    DeviceObjectArchive::ShaderIndexArray Indices;
    bool                                  IsStandalone;
};
using DeviceShaderReferences = std::array<std::vector<ShaderReferences>, static_cast<size_t>(DeviceObjectArchive::DeviceType::Count)>;

void CollectShaderReferences(DeviceObjectArchive::ResourceType  Type,
                             DeviceObjectArchive::ResourceData& Resource,
                             DeviceShaderReferences&            References,
                             DynamicLinearAllocator&            Allocator)
{
    using ResourceType = DeviceObjectArchive::ResourceType;
    static_assert(static_cast<size_t>(ResourceType::Count) == 8, "Did you add a new resource type? You may need to handle it here.");

    const bool IsStandalone = Type == ResourceType::StandaloneShader;
    const bool IsPipeline =
        (Type == ResourceType::GraphicsPipeline ||
         Type == ResourceType::ComputePipeline ||
         Type == ResourceType::RayTracingPipeline ||
         Type == ResourceType::TilePipeline);
    if (!IsStandalone && !IsPipeline)
        return;

    for (size_t i = 0; i < References.size(); ++i)
    {
        SerializedData& DeviceData = Resource.DeviceSpecific[i];
        if (!DeviceData)
            continue;

        DeviceObjectArchive::ShaderIndexArray Indices;
        Serializer<SerializerMode::Read>      Reader{DeviceData};
        if (IsStandalone)
        {
            Uint32* pIndex = Allocator.Construct<Uint32>();
            if (!Reader(*pIndex))
                LOG_ERROR_AND_THROW("Failed to deserialize standalone shader index. Archive file may be corrupted or invalid.");
            Indices = {pIndex, 1};
        }
        else if (!PSOSerializer<SerializerMode::Read>::SerializeShaderIndices(Reader, Indices, &Allocator))
        {
            LOG_ERROR_AND_THROW("Failed to deserialize PSO shader indices. Archive file may be corrupted or invalid.");
        }
        VERIFY_EXPR(Reader.IsEnded());
        if (Indices.Count != 0)
            References[i].push_back({DeviceData, Indices, IsStandalone});
    }
}

std::vector<Uint32> CopyReferencedShaders(const std::vector<ShaderReferences>&                References,
                                          const std::vector<DeviceObjectArchive::ShaderData>& SrcShaders,
                                          std::vector<DeviceObjectArchive::ShaderData>&       DstShaders)
{
    constexpr Uint32    Unused     = ~0u;
    constexpr Uint32    Referenced = 0;
    std::vector<Uint32> IndexMap(SrcShaders.size(), Unused);
    for (const ShaderReferences& Ref : References)
    {
        for (Uint32 j = 0; j < Ref.Indices.Count; ++j)
        {
            const Uint32 Idx = Ref.Indices.pIndices[j];
            if (Idx >= SrcShaders.size())
                LOG_ERROR_AND_THROW("Shader index is out of range. Archive file may be corrupted or invalid.");
            IndexMap[Idx] = Referenced;
        }
    }

    // Keep source order so that merging into an empty archive preserves the
    // indices used to compare duplicate resources.
    IMemoryAllocator& Allocator = GetRawAllocator();
    DstShaders.reserve(DstShaders.size() + std::count(IndexMap.begin(), IndexMap.end(), Referenced));
    for (size_t i = 0; i < SrcShaders.size(); ++i)
    {
        if (IndexMap[i] == Unused)
            continue;

        IndexMap[i] = StaticCast<Uint32>(DstShaders.size());
        DstShaders.emplace_back(SrcShaders[i].MakeCopy(Allocator));
    }
    return IndexMap;
}

void RemapShaderIndices(const std::vector<ShaderReferences>& References,
                        const std::vector<Uint32>&           IndexMap)
{
    std::vector<Uint32> NewIndices;
    for (const ShaderReferences& Ref : References)
    {
        Serializer<SerializerMode::Write> Writer{Ref.DeviceData};
        if (Ref.IsStandalone)
        {
            Writer(IndexMap[Ref.Indices.pIndices[0]]);
        }
        else
        {
            NewIndices.resize(Ref.Indices.Count);
            for (Uint32 j = 0; j < Ref.Indices.Count; ++j)
                NewIndices[j] = IndexMap[Ref.Indices.pIndices[j]];

            PSOSerializer<SerializerMode::Write>::SerializeShaderIndices(Writer, {NewIndices.data(), Ref.Indices.Count}, nullptr);
        }
        VERIFY_EXPR(Writer.IsEnded());
    }
}

} // namespace

void DeviceObjectArchive::Merge(const DeviceObjectArchive& Src) noexcept(false)
{
    if (m_ContentVersion != Src.m_ContentVersion)
        LOG_WARNING_MESSAGE("Merging archives with different content versions (", m_ContentVersion, " and ", Src.m_ContentVersion, ").");

    IMemoryAllocator&      Allocator = GetRawAllocator();
    DynamicLinearAllocator DynAllocator{Allocator};
    DeviceShaderReferences References;

    for (const auto& src_res_it : Src.m_NamedResources)
    {
        const ResourceType ResType = src_res_it.first.GetType();
        const char*        ResName = src_res_it.first.GetName();

        auto it_inserted = m_NamedResources.try_emplace(NamedResourceKey{ResType, ResName, /*CopyName = */ true});
        if (!it_inserted.second)
        {
            if (it_inserted.first->second != src_res_it.second)
                LOG_WARNING_MESSAGE("Failed to copy resource '", ResName, "': resource with the same name already exists.");

            continue;
        }

        ResourceData& DstResource = it_inserted.first->second;
        DstResource               = src_res_it.second.MakeCopy(Allocator);
        CollectShaderReferences(ResType, DstResource, References, DynAllocator);
    }

    for (size_t i = 0; i < References.size(); ++i)
    {
        if (References[i].empty())
            continue;

        const auto IndexMap = CopyReferencedShaders(References[i], Src.m_DeviceShaders[i], m_DeviceShaders[i]);
        RemapShaderIndices(References[i], IndexMap);
    }
}

void DeviceObjectArchive::Serialize(IFileStream* pStream, ARCHIVE_COMPRESSION_MODE CompressionMode) const
{
    DEV_CHECK_ERR(pStream != nullptr, "File stream must not be null");
    RefCntAutoPtr<IDataBlob> pDataBlob;
    Serialize(&pDataBlob, CompressionMode);
    if (pDataBlob)
    {
        pStream->Write(pDataBlob->GetConstDataPtr(), pDataBlob->GetSize());
    }
}

} // namespace Diligent
