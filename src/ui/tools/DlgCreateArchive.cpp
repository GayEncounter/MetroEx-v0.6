#include "mycommon.h"
#include "core/ToolsService.h"

#include "DlgCreateArchive.h"
#include "ui/ChooseFolderDlg.h"
#include "ui/UIHelpers.h"

namespace MetroEX {

    void DlgCreateArchive::txtSourceFolder_TextChanged(System::Object^, System::EventArgs^) {
        this->CheckAndUnlockCreateBtn();
    }

    void DlgCreateArchive::txtTargetPath_TextChanged(System::Object^, System::EventArgs^) {
        this->CheckAndUnlockCreateBtn();
    }

    void DlgCreateArchive::txtBlobFileName_TextChanged(System::Object^, System::EventArgs^) {
        this->CheckAndUnlockCreateBtn();
    }

    void DlgCreateArchive::btnChooseSrcFolder_Click(System::Object^, System::EventArgs^) {
        fs::path folderPath = ChooseFolderDialog::ChooseFolder("Choose content foder...", this->Handle.ToPointer());
        if (!folderPath.empty()) {
            std::error_code err;
            fs::directory_entry sourceFolder(folderPath, err);
            if (sourceFolder.exists() && sourceFolder.is_directory() && folderPath.stem() == L"content") {
                this->txtSourceFolder->Text = PathToString(folderPath);
            } else {
                MetroEX::ShowErrorMessageBox(this, L"Please choose directory named \"content\" !");
            }
        }
    }

    void DlgCreateArchive::btnChooseTarget_Click(System::Object^, System::EventArgs^) {
        if (this->radioCreateNewArchive->Checked) {
            SaveFileDialog sfd;
            sfd.Title = L"Save vfx archive...";
            sfd.Filter = L"Archive description (*.vfx)|*.vfx";
            sfd.FileName = L"patch_00.vfx";
            sfd.FilterIndex = 0;
            sfd.RestoreDirectory = true;
            sfd.OverwritePrompt = true;
            if (sfd.ShowDialog(this) == System::Windows::Forms::DialogResult::OK) {
                this->txtTargetPath->Text = sfd.FileName;
            }
        } else {
            OpenFileDialog ofd;
            ofd.Title = L"Choose vfx archive to modify...";
            ofd.Filter = L"Archive description (*.vfx)|*.vfx";
            ofd.FilterIndex = 0;
            ofd.CheckFileExists = true;
            ofd.RestoreDirectory = true;
            if (ofd.ShowDialog(this) == System::Windows::Forms::DialogResult::OK) {
                this->txtTargetPath->Text = ofd.FileName;
            }
        }
    }

    void DlgCreateArchive::btnCreateArchive_Click(System::Object^, System::EventArgs^) {
        fs::path vfxPath = StringToPath(this->txtTargetPath->Text);
        fs::path sourcePath = StringToPath(this->txtSourceFolder->Text);

        mex::ToolResult res;
        if (this->radioCreateNewArchive->Checked) {
            res = mex::ToolsService::CreateVfxArchive(sourcePath, vfxPath);
        } else {
            CharString blobName = NetToCharStr(this->txtBlobFileName->Text);
            res = mex::ToolsService::ModifyVfxArchive(sourcePath, vfxPath, blobName);
        }

        if (!res.ok) {
            MetroEX::ShowErrorMessageBox(this, L"Operation failed :(");
        } else {
            MetroEX::ShowInfoMessageBox(this, L"Operation succeeded :)");
        }
    }

    void DlgCreateArchive::radioButtons_CheckedChanged(System::Object^ sender, System::EventArgs^ e) {
        this->txtBlobFileName->Enabled = !this->radioCreateNewArchive->Checked;
        this->CheckAndUnlockCreateBtn();
    }

    void DlgCreateArchive::CheckAndUnlockCreateBtn() {
        std::error_code err;
        fs::directory_entry sourceFolder(StringToPath(this->txtSourceFolder->Text), err);
        const bool sourceValid = sourceFolder.exists();

        fs::path targetPath = StringToPath(this->txtTargetPath->Text);

        bool targetValid = false;
        if (this->radioCreateNewArchive->Checked) {
            targetValid = !targetPath.empty() && targetPath.has_extension() && (targetPath.extension() == L".vfx");
        } else {
            fs::directory_entry targetArchive(targetPath, err);
            targetValid = targetArchive.exists() && targetPath.extension() == L".vfx";
            targetValid = targetValid && (this->txtBlobFileName->Text->Length > 5);
        }

        this->btnCreateArchive->Enabled = sourceValid && targetValid;
    }

    // Legacy private methods retained as thin wrappers if declared in header
    void DlgCreateArchive::CollectFilesAndFolders(const fs::path&, MyArray<DirEntry>&) {}
    bool DlgCreateArchive::WriteFilesBlob(const fs::path&, MyArray<DirEntry>&) { return false; }
    bool DlgCreateArchive::WriteArchiveDescriptionFile(const fs::path&, const CharString&, const MyArray<DirEntry>&) { return false; }
    bool DlgCreateArchive::ModifyArchiveDescriptionFile(const fs::path&, const CharString&, const MyArray<DirEntry>&) { return false; }

} // namespace MetroEX
