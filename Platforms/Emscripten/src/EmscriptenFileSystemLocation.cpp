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

#include "EmscriptenFileSystemLocation.hpp"
#include "EmscriptenBrowserObject.hpp"
#include "../../Basic/interface/BasicFileSystem.hpp"

#include <utility>

namespace Diligent
{

EmscriptenFileSystemLocation::EmscriptenFileSystemLocation(const Char* Path) :
    EmscriptenFileSystemLocation{String{Path ? Path : ""}}
{}

EmscriptenFileSystemLocation::EmscriptenFileSystemLocation(String Path) :
    m_PathOrName{std::move(Path)}
{
    BasicFileSystem::CorrectSlashes(m_PathOrName);
}

EmscriptenFileSystemLocation::EmscriptenFileSystemLocation(std::shared_ptr<const EmscriptenBrowserObject> Handle, String Name) :
    m_PathOrName{Handle ? std::move(Name) : String{}},
    m_Handle{std::move(Handle)}
{}

EmscriptenFileSystemLocation& EmscriptenFileSystemLocation::operator=(EmscriptenFileSystemLocation&& Other) noexcept
{
    if (this != &Other)
    {
        m_PathOrName = std::exchange(Other.m_PathOrName, String{});
        m_Handle     = std::move(Other.m_Handle);
    }
    return *this;
}

uint32_t EmscriptenFileSystemLocation::GetNativeHandle() const noexcept
{
    return m_Handle ? m_Handle->GetId() : 0;
}

} // namespace Diligent
