#include "mycommon.h"
#include "core/ToolsService.h"

#include <msclr/gcroot.h>

#include "DlgConvertTextures.h"
#include "ui/ChooseFolderDlg.h"
#include "ui/UIHelpers.h"

namespace MetroEX {
    delegate void SafeCallDelegate();
    delegate void SafeCallDelegate1(System::Object^);

    struct ConvertLogCallback {
        msclr::gcroot<DlgConvertTextures^> dlg;
        void operator()(const CharString& msg) const {
            DlgConvertTextures^ d = dlg;
            if (d && !d->IsDisposed) {
                d->Invoke(gcnew SafeCallDelegate1(d, &DlgConvertTextures::LogAction), ToNetString(msg));
            }
        }
    };

    struct ConvertStopCallback {
        msclr::gcroot<DlgConvertTextures^> dlg;
        bool operator()() const {
            DlgConvertTextures^ d = dlg;
            return (!d || d->IsDisposed || d->IsStopRequested());
        }
    };

    struct ConvertProgressCallback {
        msclr::gcroot<DlgConvertTextures^> dlg;
        void operator()(size_t current, size_t total) const {
            DlgConvertTextures^ d = dlg;
            if (!d || d->IsDisposed) return;
            if (current == 0) {
                d->Invoke(gcnew SafeCallDelegate1(d, &DlgConvertTextures::InitProgressBar), scast<int>(total));
            } else {
                d->Invoke(gcnew SafeCallDelegate(d, &DlgConvertTextures::StepProgressBar));
            }
        }
    };

    void DlgConvertTextures::txtPath_TextChanged(System::Object^, System::EventArgs^) {
        std::error_code err;
        fs::directory_entry entry(StringToPath(this->txtPath->Text), err);
        this->btnConvert->Enabled = entry.exists() ? true : false;
    }

    void DlgConvertTextures::btnChooseFile_Click(System::Object^, System::EventArgs^) {
        OpenFileDialog ofd;
        ofd.Title = L"Open image file...";
        ofd.Filter = L"Image files (*.tga;*.png)|*.tga;*.png";
        ofd.FilterIndex = 0;
        ofd.RestoreDirectory = true;
        if (ofd.ShowDialog(this) == System::Windows::Forms::DialogResult::OK) {
            this->txtPath->Text = ofd.FileName;
        }
    }

    void DlgConvertTextures::btnChooseFolder_Click(System::Object^, System::EventArgs^) {
        fs::path folderPath = ChooseFolderDialog::ChooseFolder("Choose textures foder...", this->Handle.ToPointer());
        if (!folderPath.empty()) {
            this->txtPath->Text = PathToString(folderPath);
        }
    }

    void DlgConvertTextures::btnConvert_Click(System::Object^ sender, System::EventArgs^ e) {
        if (mConversionInProgress) {
            return;
        }

        std::error_code err;
        fs::path path = StringToPath(this->txtPath->Text);
        fs::directory_entry entry(path, err);
        if (entry.exists()) {
            if (entry.is_regular_file()) {
                if (!this->ConvertOneFile(path)) {
                    System::Windows::Forms::MessageBox::Show(this, L"Failed to convert:\r\n" + PathToString(path), this->Text, MessageBoxButtons::OK, MessageBoxIcon::Error);
                } else {
                    System::Windows::Forms::MessageBox::Show(this, L"Successfully converted:\r\n" + PathToString(path), this->Text, MessageBoxButtons::OK, MessageBoxIcon::Information);
                }
            } else {
                mIncludeSubfolders = this->chkWithSubfolders->Checked;
                mConversionThread = gcnew System::Threading::Thread(gcnew System::Threading::ParameterizedThreadStart(this, &DlgConvertTextures::ConversionThreadFunc));
                mConversionThread->Start(PathToString(path));
            }
        }
    }

    void DlgConvertTextures::btnStop_Click(System::Object^, System::EventArgs^) {
        mStopRequested = true;
    }

    void DlgConvertTextures::DlgConvertTextures_FormClosing(System::Object^, System::Windows::Forms::FormClosingEventArgs^) {
        this->btnStop_Click(nullptr, nullptr);
    }

    bool DlgConvertTextures::ConvertOneFile(const fs::path& path) {
        ConvertLogCallback logCb;
        logCb.dlg = this;
        mex::ToolResult res = mex::ToolsService::ConvertTextureFile(path, fs::path(), logCb);
        return res.ok;
    }

    void DlgConvertTextures::ConvertFolder(const fs::path& path) {
        ConvertLogCallback logCb;
        logCb.dlg = this;
        ConvertStopCallback stopCb;
        stopCb.dlg = this;
        ConvertProgressCallback progCb;
        progCb.dlg = this;

        mex::ToolsService::ConvertTextureFolder(path, mIncludeSubfolders, stopCb, progCb, logCb);
    }

    void DlgConvertTextures::ConversionThreadFunc(Object^ pathStr) {
        mStopRequested = false;
        mConversionInProgress = true;

        this->Invoke(gcnew SafeCallDelegate(this, &DlgConvertTextures::DisableUI));

        fs::path path = StringToPath(pathStr->ToString());
        this->ConvertFolder(path);

        this->Invoke(gcnew SafeCallDelegate(this, &DlgConvertTextures::EnableUI));

        mConversionInProgress = false;
    }

    void DlgConvertTextures::LogAction(System::Object^ str) {
        this->txtLog->AppendText(safe_cast<String^>(str) + L"\r\n");
    }

    void DlgConvertTextures::DisableUI() {
        this->txtPath->Enabled = false;
        this->chkWithSubfolders->Enabled = false;
        this->btnChooseFile->Enabled = false;
        this->btnChooseFolder->Enabled = false;
        this->btnConvert->Enabled = false;
        this->btnStop->Enabled = true;
    }

    void DlgConvertTextures::EnableUI() {
        this->txtPath->Enabled = true;
        this->chkWithSubfolders->Enabled = true;
        this->btnChooseFile->Enabled = true;
        this->btnChooseFolder->Enabled = true;
        this->btnConvert->Enabled = true;
        this->btnStop->Enabled = false;
    }

    void DlgConvertTextures::InitProgressBar(System::Object^ obj) {
        int numFiles = safe_cast<int>(obj);
        this->prbProgress->Minimum = 0;
        this->prbProgress->Maximum = numFiles;
        this->prbProgress->Step = 1;
        this->prbProgress->Value = 0;
    }

    void DlgConvertTextures::StepProgressBar() {
        this->prbProgress->PerformStep();
    }

} // namespace MetroEX
