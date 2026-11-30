#pragma once
#include <msclr/marshal_cppstd.h>
#include "mycommon.h"
#include "metro/MetroTexturesDatabase.h"
#include "MainForm.h"
#include "ui/TexturePropertiesViewer.h"
#include "ui/NodeSorter.h"

namespace MetroEX {

    using namespace System;
    using namespace System::ComponentModel;
    using namespace System::Collections;
    using namespace System::Windows::Forms;
    using namespace System::Data;
    using namespace System::Drawing;

    public ref class TexturesDatabaseViewer : public System::Windows::Forms::Form {
    public:
        TexturesDatabaseViewer(MainForm^ form, System::Windows::Forms::ImageList^ imageList);

    protected:
        ~TexturesDatabaseViewer();

    private:
        System::Windows::Forms::SplitContainer^      splitContainer1;
        System::Windows::Forms::PropertyGrid^        propertyGrid;
        MetroEXControls::FilterableTreeView^         filterableTreeView;
        System::Windows::Forms::Panel^               pnlPreviewBar;
        System::Windows::Forms::PictureBox^          picPreview;
        System::Windows::Forms::Label^               lblPreviewTitle;
        System::Windows::Forms::Label^               lblPreviewMeta;
        System::Windows::Forms::Button^              btnJumpToExplorer;
        System::ComponentModel::IContainer^          components;

#pragma region Windows Form Designer generated code
        void InitializeComponent(void)
        {
            this->splitContainer1 = (gcnew System::Windows::Forms::SplitContainer());
            this->filterableTreeView = (gcnew MetroEXControls::FilterableTreeView());
            this->propertyGrid = (gcnew System::Windows::Forms::PropertyGrid());
            this->pnlPreviewBar = (gcnew System::Windows::Forms::Panel());
            this->picPreview = (gcnew System::Windows::Forms::PictureBox());
            this->lblPreviewTitle = (gcnew System::Windows::Forms::Label());
            this->lblPreviewMeta = (gcnew System::Windows::Forms::Label());
            this->btnJumpToExplorer = (gcnew System::Windows::Forms::Button());
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->splitContainer1))->BeginInit();
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->picPreview))->BeginInit();
            this->splitContainer1->Panel1->SuspendLayout();
            this->splitContainer1->Panel2->SuspendLayout();
            this->splitContainer1->SuspendLayout();
            this->pnlPreviewBar->SuspendLayout();
            this->SuspendLayout();
            //
            // splitContainer1
            //
            this->splitContainer1->Dock = System::Windows::Forms::DockStyle::Fill;
            this->splitContainer1->Location = System::Drawing::Point(0, 0);
            this->splitContainer1->Name = L"splitContainer1";
            this->splitContainer1->Panel1->Controls->Add(this->filterableTreeView);
            this->splitContainer1->Panel2->Controls->Add(this->propertyGrid);
            this->splitContainer1->Panel2->Controls->Add(this->pnlPreviewBar);
            this->splitContainer1->Size = System::Drawing::Size(1020, 740);
            this->splitContainer1->SplitterDistance = 350;
            this->splitContainer1->TabIndex = 1;
            //
            // filterableTreeView
            //
            this->filterableTreeView->Dock = System::Windows::Forms::DockStyle::Fill;
            this->filterableTreeView->FilterPlaceholder = L"Filter textures database...";
            this->filterableTreeView->FilterTimeout = 400;
            this->filterableTreeView->Location = System::Drawing::Point(0, 0);
            this->filterableTreeView->Margin = System::Windows::Forms::Padding(0);
            this->filterableTreeView->Name = L"filterableTreeView";
            this->filterableTreeView->Size = System::Drawing::Size(350, 740);
            this->filterableTreeView->TabIndex = 0;
            //
            // pnlPreviewBar (Live Thumbnail + Quick Jump)
            //
            this->pnlPreviewBar->Dock = System::Windows::Forms::DockStyle::Top;
            this->pnlPreviewBar->Height = 148;
            this->pnlPreviewBar->Name = L"pnlTexDbPreview";
            this->pnlPreviewBar->Tag = L"header";
            this->pnlPreviewBar->Padding = System::Windows::Forms::Padding(10);

            this->picPreview->Location = System::Drawing::Point(12, 10);
            this->picPreview->Size = System::Drawing::Size(128, 128);
            this->picPreview->SizeMode = System::Windows::Forms::PictureBoxSizeMode::Zoom;
            this->picPreview->BorderStyle = System::Windows::Forms::BorderStyle::FixedSingle;
            this->picPreview->BackColor = MetroEXControls::MetroTheme::SurfaceInput;
            this->picPreview->Name = L"picTexDbPreview";

            this->lblPreviewTitle->Location = System::Drawing::Point(152, 14);
            this->lblPreviewTitle->Size = System::Drawing::Size(488, 24);
            this->lblPreviewTitle->Anchor = static_cast<AnchorStyles>(AnchorStyles::Top | AnchorStyles::Left | AnchorStyles::Right);
            this->lblPreviewTitle->Text = L"Select a texture to inspect";
            this->lblPreviewTitle->Tag = L"display_sm";
            this->lblPreviewTitle->Name = L"lblTexDbPreviewTitle";

            this->lblPreviewMeta->Location = System::Drawing::Point(150, 40);
            this->lblPreviewMeta->Size = System::Drawing::Size(490, 54);
            this->lblPreviewMeta->Anchor = static_cast<AnchorStyles>(AnchorStyles::Top | AnchorStyles::Left | AnchorStyles::Right);
            this->lblPreviewMeta->Text = L"Browse Exodus textures_handles_storage.bin or Redux per-texture .bin descriptors.";
            this->lblPreviewMeta->Tag = L"muted";
            this->lblPreviewMeta->Name = L"lblTexDbPreviewMeta";

            this->btnJumpToExplorer->Location = System::Drawing::Point(150, 106);
            this->btnJumpToExplorer->Size = System::Drawing::Size(156, 28);
            this->btnJumpToExplorer->Name = L"btnTexDbJump";
            this->btnJumpToExplorer->Text = L"Open in Explorer";
            this->btnJumpToExplorer->Tag = L"accent";
            this->btnJumpToExplorer->Enabled = false;
            this->btnJumpToExplorer->Click += gcnew System::EventHandler(this, &TexturesDatabaseViewer::btnJumpToExplorer_Click);

            this->pnlPreviewBar->Controls->Add(this->picPreview);
            this->pnlPreviewBar->Controls->Add(this->lblPreviewTitle);
            this->pnlPreviewBar->Controls->Add(this->lblPreviewMeta);
            this->pnlPreviewBar->Controls->Add(this->btnJumpToExplorer);
            //
            // propertyGrid
            //
            this->propertyGrid->Dock = System::Windows::Forms::DockStyle::Fill;
            this->propertyGrid->Location = System::Drawing::Point(0, 148);
            this->propertyGrid->Name = L"propertyGrid";
            this->propertyGrid->Size = System::Drawing::Size(666, 592);
            this->propertyGrid->TabIndex = 0;
            //
            // TexturesDatabaseViewer
            //
            this->AutoScaleDimensions = System::Drawing::SizeF(6, 13);
            this->AutoScaleMode = System::Windows::Forms::AutoScaleMode::Font;
            this->ClientSize = System::Drawing::Size(1020, 740);
            this->Controls->Add(this->splitContainer1);
            this->Name = L"TexturesDatabaseViewer";
            this->StartPosition = System::Windows::Forms::FormStartPosition::CenterParent;
            this->Text = L"Textures Database Viewer";
            this->pnlPreviewBar->ResumeLayout(false);
            this->splitContainer1->Panel1->ResumeLayout(false);
            this->splitContainer1->Panel2->ResumeLayout(false);
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->picPreview))->EndInit();
            (cli::safe_cast<System::ComponentModel::ISupportInitialize^>(this->splitContainer1))->EndInit();
            this->splitContainer1->ResumeLayout(false);
            this->ResumeLayout(false);
        }
#pragma endregion

    private:
        void FillWithData();
        void UpdateThumbnailPreview(const MetroTextureInfo& texInfo, String^ realPath);
        TreeNode^ mOriginalRootNode;
        MainForm^ mMainForm;
        array<String^>^ mFileExtensions;
        TexturePropertiesViewer^ mPropertiesViewer;
        String^ GetRealPath(const size_t index);
        void SelectNode(TreeNode^ node);
        void SelectTexture(TreeNode^ node);
        void SortNodesRecursively(TreeNode^ parent, NodeSorter^ sorter);
        void filterableTreeView_NodeMouseDoubleClick(System::Object^ sender, System::Windows::Forms::TreeNodeMouseClickEventArgs^ e);
        void filterableTreeView_AfterCollapse(System::Object^ sender, System::Windows::Forms::TreeViewEventArgs^ e);
        void filterableTreeView_AfterExpand(System::Object^ sender, System::Windows::Forms::TreeViewEventArgs^ e);
        void filterableTreeView_AfterSelect(System::Object^ sender, System::Windows::Forms::TreeViewEventArgs^ e);
        void filterableTreeView_KeyUp(System::Object^ sender, System::Windows::Forms::KeyEventArgs^ e);
        void btnJumpToExplorer_Click(System::Object^ sender, System::EventArgs^ e);

    public:
        bool FindAndSelect(String^ text);
        int  GetIndexedCount() { return scast<int>(MetroTexturesDatabase::Get().GetNumTextures()); }
    };
}
