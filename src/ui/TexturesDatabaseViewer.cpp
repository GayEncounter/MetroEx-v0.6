#include "TexturesDatabaseViewer.h"
#include "ui/MainForm.h"
#include "ui/NodeSorter.h"
#include "ui/UIHelpers.h"
#include "metro/MetroFileSystem.h"
#include "metro/MetroTexture.h"

static const int kImageIdxFile = 6;
static const int kImageIdxFolderClosed = 0;
static const int kImageIdxFolderOpen = 1;

namespace MetroEX {
    TexturesDatabaseViewer::TexturesDatabaseViewer(MainForm^ form, System::Windows::Forms::ImageList^ imageList) {
        InitializeComponent();

        mMainForm = form;
        mOriginalRootNode = nullptr;
        mPropertiesViewer = nullptr;

        // Support BOTH Exodus (.2048/.1024/.512) and Redux crunched + DDS textures!
        mFileExtensions = gcnew array<String^>(7);
        mFileExtensions[0] = L".2048c";
        mFileExtensions[1] = L".2048";
        mFileExtensions[2] = L".1024c";
        mFileExtensions[3] = L".1024";
        mFileExtensions[4] = L".512c";
        mFileExtensions[5] = L".512";
        mFileExtensions[6] = L".dds";

        this->filterableTreeView->TreeView->ImageList = imageList;
        MetroEXControls::MetroTheme::Apply(this);

        this->FillWithData();
    }

    TexturesDatabaseViewer::~TexturesDatabaseViewer() {
        if (this->picPreview && this->picPreview->Image) {
            delete this->picPreview->Image;
            this->picPreview->Image = nullptr;
        }
        if (this->filterableTreeView) {
            this->filterableTreeView->SuppressRedrawAndClear();
        }

        MySafeDelete(mFileExtensions);
        MySafeDelete(mPropertiesViewer);
        MySafeDelete(components);
    }

    void TexturesDatabaseViewer::FillWithData() {
        System::Windows::Forms::Cursor::Current = System::Windows::Forms::Cursors::WaitCursor;

        if (MetroTexturesDatabase::Get().IsReduxMode()) {
            MetroTexturesDatabase::Get().EnsureReduxIndexed();
        }
        if (!MetroTexturesDatabase::Get().Good()) {
            System::Windows::Forms::Cursor::Current = System::Windows::Forms::Cursors::Arrow;
            return;
        }

        const size_t totalTextures = MetroTexturesDatabase::Get().GetNumTextures();
        this->Text = String::Format(
            L"Textures Database Viewer \u2014 {0:N0} textures ({1})",
            totalTextures,
            MetroTexturesDatabase::Get().IsReduxMode() ? L"Redux .bin" : L"Exodus DB");

        this->filterableTreeView->TreeView->BeginUpdate();
        this->filterableTreeView->TreeView->Nodes->Clear();

        mOriginalRootNode = this->filterableTreeView->TreeView->Nodes->Add(L"textures");
        mOriginalRootNode->ImageIndex = kImageIdxFolderClosed;
        mOriginalRootNode->SelectedImageIndex = kImageIdxFolderClosed;

        auto folderMap = gcnew System::Collections::Generic::Dictionary<String^, TreeNode^>(System::StringComparer::OrdinalIgnoreCase);

        for (size_t i = 0; i < totalTextures; ++i) {
            const MetroTextureInfo& texInfo = MetroTexturesDatabase::Get().GetTextureInfo(i);
            String^ name = ToNetString(texInfo.name);
            array<String^>^ parts = name->Split(L'\\');

            TreeNode^ parentNode = mOriginalRootNode;
            String^ accPath = String::Empty;
            for (int p = 0; p < parts->Length - 1; ++p) {
                accPath = (p == 0) ? parts[p] : (accPath + L"\\" + parts[p]);
                TreeNode^ foundNode = nullptr;
                if (!folderMap->TryGetValue(accPath, foundNode)) {
                    foundNode = parentNode->Nodes->Add(parts[p]);
                    foundNode->ImageIndex = kImageIdxFolderClosed;
                    foundNode->SelectedImageIndex = kImageIdxFolderClosed;
                    folderMap->Add(accPath, foundNode);
                }
                parentNode = foundNode;
            }

            TreeNode^ node = parentNode->Nodes->Add(parts[parts->Length - 1]);
            node->Tag = i;
            node->ImageIndex = kImageIdxFile;
            node->SelectedImageIndex = kImageIdxFile;
        }

        NodeSorter^ sorter = gcnew NodeSorter();
        this->SortNodesRecursively(mOriginalRootNode, sorter);
        delete sorter;

        mOriginalRootNode->Expand();
        this->filterableTreeView->TreeView->EndUpdate();

        this->filterableTreeView->TreeView->NodeMouseDoubleClick += (gcnew TreeNodeMouseClickEventHandler(this, &TexturesDatabaseViewer::filterableTreeView_NodeMouseDoubleClick));
        this->filterableTreeView->TreeView->AfterCollapse += (gcnew TreeViewEventHandler(this, &TexturesDatabaseViewer::filterableTreeView_AfterCollapse));
        this->filterableTreeView->TreeView->AfterExpand += (gcnew TreeViewEventHandler(this, &TexturesDatabaseViewer::filterableTreeView_AfterExpand));
        this->filterableTreeView->TreeView->AfterSelect += (gcnew TreeViewEventHandler(this, &TexturesDatabaseViewer::filterableTreeView_AfterSelect));
        this->filterableTreeView->TreeView->KeyUp += (gcnew KeyEventHandler(this, &TexturesDatabaseViewer::filterableTreeView_KeyUp));

        // Auto-select first leaf texture so thumbnail & PropertyGrid are immediately populated
        TreeNode^ firstLeaf = mOriginalRootNode;
        while (firstLeaf != nullptr && firstLeaf->Nodes->Count > 0) {
            firstLeaf->Expand();
            firstLeaf = firstLeaf->Nodes[0];
        }
        if (firstLeaf != nullptr && firstLeaf->Tag != nullptr) {
            this->filterableTreeView->TreeView->SelectedNode = firstLeaf;
        }

        System::Windows::Forms::Cursor::Current = System::Windows::Forms::Cursors::Arrow;
    }

    void TexturesDatabaseViewer::SortNodesRecursively(TreeNode^ parent, NodeSorter^ sorter) {
        array<TreeNode^>^ nodes = gcnew array<TreeNode^>(parent->Nodes->Count);
        parent->Nodes->CopyTo(nodes, 0);
        System::Array::Sort(nodes, sorter);
        parent->Nodes->Clear();
        parent->Nodes->AddRange(nodes);
        delete nodes;

        for (int i = 0; i < parent->Nodes->Count; ++i) {
            if (parent->Nodes[i]->Nodes->Count > 0) {
                this->SortNodesRecursively(parent->Nodes[i], sorter);
            }
        }
    }

    void TexturesDatabaseViewer::filterableTreeView_NodeMouseDoubleClick(System::Object^, System::Windows::Forms::TreeNodeMouseClickEventArgs^ e) {
        if (e->Button == System::Windows::Forms::MouseButtons::Left) {
            this->SelectTexture(e->Node);
        }
    }

    String^ TexturesDatabaseViewer::GetRealPath(const size_t index) {
        const MetroTextureInfo& texInfo = MetroTexturesDatabase::Get().GetTextureInfo(index);
        const CharString& sourceName = MetroTexturesDatabase::Get().GetSourceName(texInfo.name);
        return ToNetString(sourceName.empty() ? texInfo.name : sourceName);
    }

    void TexturesDatabaseViewer::filterableTreeView_AfterCollapse(System::Object^, System::Windows::Forms::TreeViewEventArgs^ e) {
        e->Node->ImageIndex = kImageIdxFolderClosed;
        e->Node->SelectedImageIndex = kImageIdxFolderClosed;
    }

    void TexturesDatabaseViewer::filterableTreeView_AfterExpand(System::Object^, System::Windows::Forms::TreeViewEventArgs^ e) {
        e->Node->ImageIndex = kImageIdxFolderOpen;
        e->Node->SelectedImageIndex = kImageIdxFolderOpen;
    }

    void TexturesDatabaseViewer::filterableTreeView_AfterSelect(System::Object^, System::Windows::Forms::TreeViewEventArgs^ e) {
        this->SelectNode(e->Node);
    }

    void TexturesDatabaseViewer::filterableTreeView_KeyUp(System::Object^, System::Windows::Forms::KeyEventArgs^ e) {
        if (e->KeyCode == Keys::Enter) {
            SelectTexture(this->filterableTreeView->TreeView->SelectedNode);
        }
    }

    void TexturesDatabaseViewer::btnJumpToExplorer_Click(System::Object^, System::EventArgs^) {
        TreeNode^ sel = this->filterableTreeView->TreeView->SelectedNode;
        if (sel != nullptr) {
            this->SelectTexture(sel);
        }
    }

    bool TexturesDatabaseViewer::FindAndSelect(String^ text) {
        return this->filterableTreeView->FindAndSelect(text, nullptr);
    }

    void TexturesDatabaseViewer::UpdateThumbnailPreview(const MetroTextureInfo& texInfo, String^ realPath) {
        if (this->picPreview->Image != nullptr) {
            delete this->picPreview->Image;
            this->picPreview->Image = nullptr;
        }

        this->lblPreviewTitle->Text = ToNetString(texInfo.name);
        String^ bumpStr = texInfo.bump_name.empty() ? L"-" : ToNetString(texInfo.bump_name);
        String^ detStr  = texInfo.det_name.empty() ? L"-" : ToNetString(texInfo.det_name);
        this->lblPreviewMeta->Text = String::Format(
            L"{0}\u00D7{1}  \u2022  Streamable: {2}  \u2022  Mipmapped: {3}\r\nBump: {4}\r\nDetail: {5}",
            texInfo.width,
            texInfo.height,
            texInfo.streamable ? L"Yes" : L"No",
            texInfo.mipmapped ? L"Yes" : L"No",
            bumpStr,
            detStr);

        // Locate fastest-to-decode texture stream (prefer .512c/.512 for instant thumbnail, fallback to higher/dds)
        const MetroFileSystem& mfs = MetroFileSystem::Get();
        CharString base = "content\\textures\\" + NetToCharStr(realPath);
        static const char* kPreviewExts[] = { ".512c", ".512", ".1024c", ".1024", ".dds", ".2048c", ".2048" };
        MyHandle texHandle = kInvalidHandle;
        for (const char* ext : kPreviewExts) {
            texHandle = mfs.FindFile(base + ext);
            if (texHandle != kInvalidHandle) break;
        }

        this->btnJumpToExplorer->Enabled = (texHandle != kInvalidHandle);
        if (texHandle == kInvalidHandle) return;

        MemStream stream = mfs.OpenFileStream(texHandle);
        if (!stream) return;

        MetroTexture tex;
        if (!tex.LoadFromData(stream, texHandle) || tex.IsCubemap()) return;

        // Decode lowest suitable mip (around 128..256px) for near-instant thumbnail!
        size_t targetMip = 0;
        if (tex.GetNumMips() > 1 && tex.GetWidth() >= 512) {
            targetMip = (std::min<size_t>)(tex.GetNumMips() - 1, 2);
        }
        BytesArray bgra;
        size_t w = 0, h = 0;
        if (tex.GetBGRAForMip(targetMip, bgra, w, h) && w > 0 && h > 0 && !bgra.empty()) {
            Bitmap^ bmp = gcnew Bitmap(scast<int>(w), scast<int>(h), Imaging::PixelFormat::Format32bppArgb);
            Drawing::Rectangle rc(0, 0, scast<int>(w), scast<int>(h));
            Imaging::BitmapData^ bd = bmp->LockBits(rc, Imaging::ImageLockMode::WriteOnly, bmp->PixelFormat);
            memcpy(bd->Scan0.ToPointer(), bgra.data(), bgra.size());
            bmp->UnlockBits(bd);
            this->picPreview->Image = bmp;
        }
    }

    void TexturesDatabaseViewer::SelectNode(TreeNode^ node) {
        if (node == nullptr || node->Tag == nullptr || node->Nodes->Count > 0) return;

        if (mPropertiesViewer == nullptr) {
            mPropertiesViewer = gcnew TexturePropertiesViewer();
        }

        const size_t index = safe_cast<size_t>(node->Tag);
        const MetroTextureInfo& texInfo = MetroTexturesDatabase::Get().GetTextureInfo(index);
        String^ realPath = this->GetRealPath(index);

        mPropertiesViewer->SetTextureInfo(&texInfo);
        mPropertiesViewer->SetRealPath(realPath);
        this->propertyGrid->SelectedObject = mPropertiesViewer;

        this->UpdateThumbnailPreview(texInfo, realPath);
    }

    void TexturesDatabaseViewer::SelectTexture(TreeNode^ node) {
        if (node == nullptr || node->Tag == nullptr || node->Nodes->Count > 0) return;

        size_t index = safe_cast<size_t>(node->Tag);
        String^ path = this->GetRealPath(index);

        mMainForm->ResetTreeView();
        if (!mMainForm->FindAndSelect(L"content\\textures\\" + path, mFileExtensions)) {
            MetroEX::ShowErrorMessageBox(this, L"Couldn't find texture!");
        }
    }
}
