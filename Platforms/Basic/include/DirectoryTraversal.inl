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

#include <deque>
#include <functional>

#include "../../interface/FileSystemLocation.hpp"
#include "DebugUtilities.hpp"

namespace Diligent
{

struct DirectoryEntry
{
    FileSystemLocation Location;
    bool               IsDirectory = false;
};

enum class DirectoryIteratorStatus
{
    Success,
    End,
    EntryError,
    Error
};

// Returning false from VisitFile stops the traversal without reporting an error.
template <typename Cursor>
bool EnumerateDirectoryFiles(const FileSystemLocation& Root, bool IsRecursive, const std::function<bool(const FileSystemLocation&)>& VisitFile)
{
    if (!Root || !VisitFile)
    {
        LOG_ERROR_MESSAGE("Invalid directory handle or file enumeration callback");
        return false;
    }

    std::deque<Cursor> Cursors;
    Cursors.emplace_back(Root);
    DirectoryEntry Entry;
    bool           IsSuccessful = true;
    while (!Cursors.empty())
    {
        switch (Cursors.back().Next(Entry))
        {
            case DirectoryIteratorStatus::Success:
                if (Entry.IsDirectory)
                {
                    if (IsRecursive)
                        Cursors.emplace_back(Entry.Location);
                }
                else if (!VisitFile(Entry.Location))
                {
                    return IsSuccessful;
                }
                break;

            case DirectoryIteratorStatus::EntryError:
                IsSuccessful = false;
                break;

            case DirectoryIteratorStatus::Error:
                IsSuccessful = false;
                [[fallthrough]];

            case DirectoryIteratorStatus::End:
                Cursors.pop_back();
                break;
        }
    }
    return IsSuccessful;
}

} // namespace Diligent
