#pragma once
#include "mycommon.h"
#include "ChooseFolderDlg.h"
#include <cstring>
#include <msclr/marshal_cppstd.h>

namespace MetroEX {
    inline fs::path StringToPath(System::String^ s) {
        return msclr::interop::marshal_as<std::wstring>(s);
    }
    inline System::String^ PathToString(const fs::path& p) {
        return msclr::interop::marshal_as<System::String^>(p.native());
    }

    inline System::String^ ToNetString(const CharString& s) {
        if (s.empty()) {
            return System::String::Empty;
        }
        cli::array<System::Byte>^ bytes = gcnew cli::array<System::Byte>(static_cast<int>(s.size()));
        pin_ptr<System::Byte> pinned = &bytes[0];
        std::memcpy(pinned, s.data(), s.size());
        return System::Text::Encoding::UTF8->GetString(bytes);
    }
    inline System::String^ ToNetString(const WideString& s) {
        return msclr::interop::marshal_as<System::String^>(s);
    }

    inline CharString NetToCharStr(System::String^ s) {
        if (System::String::IsNullOrEmpty(s)) {
            return CharString();
        }
        cli::array<System::Byte>^ utf8 = System::Text::Encoding::UTF8->GetBytes(s);
        if (utf8->Length == 0) {
            return CharString();
        }
        CharString out(static_cast<size_t>(utf8->Length), '\0');
        pin_ptr<System::Byte> pinned = &utf8[0];
        std::memcpy(&out[0], pinned, static_cast<size_t>(utf8->Length));
        return out;
    }
    inline WideString NetToWideStr(System::String^ s) {
        return msclr::interop::marshal_as<WideString>(s);
    }

    public value struct FormBoundsSnapshot {
        bool valid;
        System::Windows::Forms::FormWindowState windowState;
        System::Drawing::Rectangle bounds;
    };

    inline FormBoundsSnapshot CaptureFormBounds(System::Windows::Forms::Form^ form) {
        FormBoundsSnapshot snap;
        snap.valid = (form != nullptr && !form->IsDisposed);
        if (snap.valid) {
            snap.windowState = form->WindowState;
            snap.bounds = (form->WindowState == System::Windows::Forms::FormWindowState::Normal)
                ? form->Bounds
                : form->RestoreBounds;
        }
        return snap;
    }

    inline void RestoreFormBoundsIfShrunk(System::Windows::Forms::Form^ form, FormBoundsSnapshot snap) {
        if (!snap.valid || form == nullptr || form->IsDisposed) {
            return;
        }
        if (snap.windowState == System::Windows::Forms::FormWindowState::Maximized) {
            if (form->WindowState != System::Windows::Forms::FormWindowState::Maximized) {
                form->WindowState = System::Windows::Forms::FormWindowState::Maximized;
                form->PerformLayout();
            }
        } else if (snap.windowState == System::Windows::Forms::FormWindowState::Normal) {
            if (form->WindowState != System::Windows::Forms::FormWindowState::Normal) {
                form->WindowState = System::Windows::Forms::FormWindowState::Normal;
            }
            if (form->Bounds != snap.bounds && snap.bounds.Width > 100 && snap.bounds.Height > 100) {
                form->Bounds = snap.bounds;
                form->PerformLayout();
            }
        }
    }

    inline System::Windows::Forms::DialogResult ShowSafeSaveFileDialog(
        System::Windows::Forms::Form^ owner,
        System::Windows::Forms::SaveFileDialog^ sfd) {
        if (sfd == nullptr) {
            return System::Windows::Forms::DialogResult::Cancel;
        }
        FormBoundsSnapshot snap = CaptureFormBounds(owner);
        System::Windows::Forms::DialogResult dr = System::Windows::Forms::DialogResult::Cancel;
        {
            mex::ScopedThreadDpiGuard dpiGuard;
            dr = (owner != nullptr) ? sfd->ShowDialog(owner) : sfd->ShowDialog();
        }
        RestoreFormBoundsIfShrunk(owner, snap);
        return dr;
    }

    inline System::Windows::Forms::DialogResult ShowSafeOpenFileDialog(
        System::Windows::Forms::Form^ owner,
        System::Windows::Forms::OpenFileDialog^ ofd) {
        if (ofd == nullptr) {
            return System::Windows::Forms::DialogResult::Cancel;
        }
        FormBoundsSnapshot snap = CaptureFormBounds(owner);
        System::Windows::Forms::DialogResult dr = System::Windows::Forms::DialogResult::Cancel;
        {
            mex::ScopedThreadDpiGuard dpiGuard;
            dr = (owner != nullptr) ? ofd->ShowDialog(owner) : ofd->ShowDialog();
        }
        RestoreFormBoundsIfShrunk(owner, snap);
        return dr;
    }

    inline fs::path ChooseFolderSafe(System::Windows::Forms::Form^ owner, const CharString& title) {
        FormBoundsSnapshot snap = CaptureFormBounds(owner);
        fs::path chosen;
        {
            mex::ScopedThreadDpiGuard dpiGuard;
            void* hwnd = (owner != nullptr && owner->IsHandleCreated) ? owner->Handle.ToPointer() : nullptr;
            chosen = ChooseFolderDialog::ChooseFolder(title, hwnd);
        }
        RestoreFormBoundsIfShrunk(owner, snap);
        return chosen;
    }

    // Message boxes
    static void ShowErrorMessageBox(System::Windows::Forms::Control^ parent, System::String^ message) {
        System::Windows::Forms::MessageBoxButtons buttons = System::Windows::Forms::MessageBoxButtons::OK;
        System::Windows::Forms::MessageBoxIcon mbicon = System::Windows::Forms::MessageBoxIcon::Error;
        System::Windows::Forms::MessageBox::Show(parent, message, parent->Text, buttons, mbicon);
    }

    static void ShowInfoMessageBox(System::Windows::Forms::Control^ parent, System::String^ message) {
        System::Windows::Forms::MessageBoxButtons buttons = System::Windows::Forms::MessageBoxButtons::OK;
        System::Windows::Forms::MessageBoxIcon mbicon = System::Windows::Forms::MessageBoxIcon::Information;
        System::Windows::Forms::MessageBox::Show(parent, message, parent->Text, buttons, mbicon);
    }
}
