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

#include "../../interface/FileDialog.hpp"

#include <memory>
#include <utility>

#include "../include/Win32PathHelper.hpp"
#include <shobjidl.h>
#include <wrl/client.h>
#include "DebugUtilities.hpp"
#include "../../../Common/interface/StringTools.hpp"

namespace Diligent
{
namespace
{

using Microsoft::WRL::ComPtr;

struct ComApartment
{
    HRESULT Status = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);

    ComApartment()                    = default;
    ComApartment(const ComApartment&) = delete;
    ComApartment& operator=(const ComApartment&) = delete;

    ~ComApartment()
    {
        if (SUCCEEDED(Status))
            CoUninitialize();
    }
};

bool CheckResult(HRESULT Result)
{
    if (FAILED(Result) && Result != HRESULT_FROM_WIN32(ERROR_CANCELLED))
        LOG_ERROR_MESSAGE("File dialog failed: ", Result);
    return SUCCEEDED(Result);
}

bool SetTitle(IFileDialog* Dialog, const FileDialogAttribs& Attribs)
{
    if (!Attribs.Title || Attribs.Title[0] == '\0')
        return true;

    const std::wstring Title = Utf8ToWide(Attribs.Title);
    return !Title.empty() && CheckResult(Dialog->SetTitle(Title.c_str()));
}

bool SetFilter(IFileDialog* Dialog, const FileDialogAttribs& Attribs, bool IsSaveDialog)
{
    const std::string_view Filter{Attribs.Extensions ? Attribs.Extensions : ""};
    std::wstring           Patterns;
    std::wstring           DefaultExtension;
    bool                   IsValid = true;
    SplitString(Filter.data(), Filter.data() + Filter.size(), ";", [&](auto Begin, auto End) {
        VERIFY(*Begin == '.' && End - Begin > 1, "Invalid file extension");
        const std::wstring Extension = Utf8ToWide(std::string_view{Begin, static_cast<size_t>(End - Begin)});
        if (Extension.empty())
        {
            IsValid = false;
            return;
        }
        if (Patterns.empty())
        {
            if (IsSaveDialog)
                DefaultExtension = Extension.substr(1);
            Patterns = L"*" + Extension;
        }
        else
        {
            Patterns += L";*" + Extension;
        }
    });
    if (!IsValid)
        return false;
    if (Patterns.empty())
        return true;

    const std::wstring Description = Attribs.Description && Attribs.Description[0] != '\0' ? Utf8ToWide(Attribs.Description) : Patterns;
    if (Description.empty())
        return false;
    const COMDLG_FILTERSPEC Filters[] = {{Description.c_str(), Patterns.c_str()}, {L"All files", L"*.*"}};
    if (!CheckResult(Dialog->SetFileTypes(2, Filters)))
        return false;
    if (IsSaveDialog && !CheckResult(Dialog->SetDefaultExtension(DefaultExtension.c_str())))
        return false;
    return true;
}

std::string GetPath(IShellItem* Item)
{
    PWSTR Path = nullptr;
    if (!CheckResult(Item->GetDisplayName(SIGDN_FILESYSPATH, &Path)))
        return {};
    const std::unique_ptr<wchar_t, decltype(&CoTaskMemFree)> Owned{Path, &CoTaskMemFree};
    return Path != nullptr ? WideToUtf8(Path) : String{};
}

ComPtr<IFileOpenDialog> ShowOpenPanel(const FileDialogAttribs& Attribs, bool IsDirectoryDialog)
{
    ComPtr<IFileOpenDialog> Dialog;
    if (!CheckResult(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(Dialog.GetAddressOf()))))
        return {};

    DWORD Options = 0;
    if (!CheckResult(Dialog->GetOptions(&Options)))
        return {};
    Options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
    Options |= IsDirectoryDialog ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST;
    if (!IsDirectoryDialog && (Attribs.Flags & FILE_DIALOG_FLAG_MULTI_SELECT) != 0)
        Options |= FOS_ALLOWMULTISELECT;
    if (!CheckResult(Dialog->SetOptions(Options)) || (!IsDirectoryDialog && !SetFilter(Dialog.Get(), Attribs, false)))
        return {};
    if (!SetTitle(Dialog.Get(), Attribs) || !CheckResult(Dialog->Show(nullptr)))
        return {};
    return Dialog;
}

} // namespace

std::vector<FileSystemLocation> FileDialog::OpenFiles(const FileDialogAttribs& Attribs)
{
    ComApartment Apartment;
    if (!CheckResult(Apartment.Status))
        return {};
    auto Dialog = ShowOpenPanel(Attribs, false);
    if (!Dialog.Get())
        return {};

    ComPtr<IShellItemArray> Items;
    if (!CheckResult(Dialog->GetResults(Items.GetAddressOf())))
        return {};
    DWORD Count = 0;
    if (!CheckResult(Items->GetCount(&Count)))
        return {};
    std::vector<FileSystemLocation> Files;
    Files.reserve(Count);
    for (DWORD Index = 0; Index < Count; ++Index)
    {
        ComPtr<IShellItem> Item;
        if (!CheckResult(Items->GetItemAt(Index, Item.GetAddressOf())))
            return {};
        String Path = GetPath(Item.Get());
        if (Path.empty())
            return {};
        Files.emplace_back(FileSystemLocation::FromNativePath(std::move(Path)));
    }
    return Files;
}

FileSystemLocation FileDialog::OpenDirectory(const FileDialogAttribs& Attribs)
{
    ComApartment Apartment;
    if (!CheckResult(Apartment.Status))
        return {};
    auto Dialog = ShowOpenPanel(Attribs, true);
    if (!Dialog.Get())
        return {};

    ComPtr<IShellItem> Item;
    if (!CheckResult(Dialog->GetResult(Item.GetAddressOf())))
        return {};
    return FileSystemLocation::FromNativePath(GetPath(Item.Get()));
}

FileSystemLocation FileDialog::SaveFile(const FileDialogAttribs& Attribs)
{
    ComApartment Apartment;
    if (!CheckResult(Apartment.Status))
        return {};
    ComPtr<IFileSaveDialog> Dialog;
    if (!CheckResult(CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(Dialog.GetAddressOf()))))
        return {};
    DWORD Options = 0;
    if (!CheckResult(Dialog->GetOptions(&Options)) ||
        !CheckResult(Dialog->SetOptions(Options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_OVERWRITEPROMPT | FOS_NOCHANGEDIR)) ||
        !SetFilter(Dialog.Get(), Attribs, true))
        return {};
    if (Attribs.DefaultFileName && Attribs.DefaultFileName[0] != '\0')
    {
        const std::wstring Name = Utf8ToWide(Attribs.DefaultFileName);
        if (Name.empty() || !CheckResult(Dialog->SetFileName(Name.c_str())))
            return {};
    }
    if (!SetTitle(Dialog.Get(), Attribs))
        return {};
    if (!CheckResult(Dialog->Show(nullptr)))
        return {};
    ComPtr<IShellItem> Item;
    if (!CheckResult(Dialog->GetResult(Item.GetAddressOf())))
        return {};
    return FileSystemLocation::FromNativePath(GetPath(Item.Get()));
}

} // namespace Diligent
