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

#include "EmscriptenBrowserObject.hpp"

#include <utility>

namespace Diligent
{

extern "C" void ReleaseBrowserObject(uint32_t Id);

EmscriptenBrowserObject::EmscriptenBrowserObject() noexcept = default;

EmscriptenBrowserObject::EmscriptenBrowserObject(uint32_t Id) noexcept :
    m_Id{Id}
{}

EmscriptenBrowserObject::~EmscriptenBrowserObject()
{
    Reset();
}

EmscriptenBrowserObject::EmscriptenBrowserObject(EmscriptenBrowserObject&& Other) noexcept :
    m_Id{std::exchange(Other.m_Id, 0)}
{}

EmscriptenBrowserObject& EmscriptenBrowserObject::operator=(EmscriptenBrowserObject&& Other) noexcept
{
    const uint32_t Id = std::exchange(Other.m_Id, 0);
    Reset();
    m_Id = Id;
    return *this;
}

uint32_t EmscriptenBrowserObject::GetId() const noexcept
{
    return m_Id;
}

std::shared_ptr<const EmscriptenBrowserObject> EmscriptenBrowserObject::Adopt(uint32_t Id)
{
    if (Id == 0)
        return {};
    return std::make_shared<EmscriptenBrowserObject>(EmscriptenBrowserObject{Id});
}

void EmscriptenBrowserObject::Reset() noexcept
{
    if (m_Id != 0)
        ReleaseBrowserObject(std::exchange(m_Id, 0));
}

} // namespace Diligent
