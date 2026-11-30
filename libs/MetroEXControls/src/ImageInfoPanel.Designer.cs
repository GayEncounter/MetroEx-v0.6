using System.Drawing;
using System.Windows.Forms;

namespace MetroEXControls {
    partial class ImageInfoPanel {
        private System.ComponentModel.IContainer components = null;

        protected override void Dispose(bool disposing) {
            if (disposing && (components != null)) {
                components.Dispose();
            }
            base.Dispose(disposing);
        }

        #region Component Designer generated code

        private void InitializeComponent() {
            this.pnlImageProps = new Panel();
            this.lblHeader = new Label();
            this.tblProps = new TableLayoutPanel();
            this.lblImgPropMips = new Label();
            this.label5 = new Label();
            this.lblImgPropHeight = new Label();
            this.label4 = new Label();
            this.lblImgPropWidth = new Label();
            this.label2 = new Label();
            this.lblImgPropCompression = new Label();
            this.label1 = new Label();
            this.lblTexTypeKey = new Label();
            this.lblImgPropTexType = new Label();
            this.lblStreamKey = new Label();
            this.lblImgPropStreamable = new Label();
            this.lblSurfaceHeader = new Label();
            this.lblBumpKey = new Label();
            this.lblImgPropBump = new Label();
            this.lblDetailKey = new Label();
            this.lblImgPropDetail = new Label();
            this.pnlExportBar = new Panel();
            this.btnExportTexture = new Button();

            this.pnlImageProps.SuspendLayout();
            this.tblProps.SuspendLayout();
            this.pnlExportBar.SuspendLayout();
            this.SuspendLayout();

            this.pnlImageProps.Dock = DockStyle.Fill;
            this.pnlImageProps.Padding = new Padding(10, 8, 10, 10);
            this.pnlImageProps.Name = "pnlImageProps";

            this.lblHeader.Dock = DockStyle.Top;
            this.lblHeader.Height = 22;
            this.lblHeader.Text = "TEXTURE PROPERTIES";
            this.lblHeader.Tag = "section";
            this.lblHeader.Name = "lblTexHeader";

            this.tblProps.Dock = DockStyle.Top;
            this.tblProps.Height = 160;
            this.tblProps.ColumnCount = 2;
            this.tblProps.RowCount = 6;
            this.tblProps.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 46F));
            this.tblProps.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 54F));
            for (int r = 0; r < 6; r++) this.tblProps.RowStyles.Add(new RowStyle(SizeType.Absolute, 26F));

            this.label1.Text = "Compression"; this.label1.Tag = "muted"; this.label1.Dock = DockStyle.Fill; this.label1.TextAlign = ContentAlignment.MiddleLeft;
            this.lblImgPropCompression.Text = "-"; this.lblImgPropCompression.Tag = "accent"; this.lblImgPropCompression.Dock = DockStyle.Fill; this.lblImgPropCompression.TextAlign = ContentAlignment.MiddleRight; this.lblImgPropCompression.Name = "lblImgPropCompression";

            this.label2.Text = "Width"; this.label2.Tag = "muted"; this.label2.Dock = DockStyle.Fill; this.label2.TextAlign = ContentAlignment.MiddleLeft;
            this.lblImgPropWidth.Text = "0"; this.lblImgPropWidth.Dock = DockStyle.Fill; this.lblImgPropWidth.TextAlign = ContentAlignment.MiddleRight; this.lblImgPropWidth.Name = "lblImgPropWidth";

            this.label4.Text = "Height"; this.label4.Tag = "muted"; this.label4.Dock = DockStyle.Fill; this.label4.TextAlign = ContentAlignment.MiddleLeft;
            this.lblImgPropHeight.Text = "0"; this.lblImgPropHeight.Dock = DockStyle.Fill; this.lblImgPropHeight.TextAlign = ContentAlignment.MiddleRight; this.lblImgPropHeight.Name = "lblImgPropHeight";

            this.label5.Text = "Mipmaps"; this.label5.Tag = "muted"; this.label5.Dock = DockStyle.Fill; this.label5.TextAlign = ContentAlignment.MiddleLeft;
            this.lblImgPropMips.Text = "0"; this.lblImgPropMips.Dock = DockStyle.Fill; this.lblImgPropMips.TextAlign = ContentAlignment.MiddleRight; this.lblImgPropMips.Name = "lblImgPropMips";

            this.lblTexTypeKey.Text = "Surface Type"; this.lblTexTypeKey.Tag = "muted"; this.lblTexTypeKey.Dock = DockStyle.Fill; this.lblTexTypeKey.TextAlign = ContentAlignment.MiddleLeft;
            this.lblImgPropTexType.Text = "-"; this.lblImgPropTexType.Dock = DockStyle.Fill; this.lblImgPropTexType.TextAlign = ContentAlignment.MiddleRight; this.lblImgPropTexType.Name = "lblImgPropTexType";

            this.lblStreamKey.Text = "Streamable"; this.lblStreamKey.Tag = "muted"; this.lblStreamKey.Dock = DockStyle.Fill; this.lblStreamKey.TextAlign = ContentAlignment.MiddleLeft;
            this.lblImgPropStreamable.Text = "-"; this.lblImgPropStreamable.Dock = DockStyle.Fill; this.lblImgPropStreamable.TextAlign = ContentAlignment.MiddleRight; this.lblImgPropStreamable.Name = "lblImgPropStreamable";

            this.tblProps.Controls.Add(this.label1, 0, 0);
            this.tblProps.Controls.Add(this.lblImgPropCompression, 1, 0);
            this.tblProps.Controls.Add(this.label2, 0, 1);
            this.tblProps.Controls.Add(this.lblImgPropWidth, 1, 1);
            this.tblProps.Controls.Add(this.label4, 0, 2);
            this.tblProps.Controls.Add(this.lblImgPropHeight, 1, 2);
            this.tblProps.Controls.Add(this.label5, 0, 3);
            this.tblProps.Controls.Add(this.lblImgPropMips, 1, 3);
            this.tblProps.Controls.Add(this.lblTexTypeKey, 0, 4);
            this.tblProps.Controls.Add(this.lblImgPropTexType, 1, 4);
            this.tblProps.Controls.Add(this.lblStreamKey, 0, 5);
            this.tblProps.Controls.Add(this.lblImgPropStreamable, 1, 5);

            this.lblSurfaceHeader.Dock = DockStyle.Top;
            this.lblSurfaceHeader.Height = 28;
            this.lblSurfaceHeader.Padding = new Padding(0, 10, 0, 0);
            this.lblSurfaceHeader.Text = "LINKED SURFACE MAPS";
            this.lblSurfaceHeader.Tag = "section";
            this.lblSurfaceHeader.Name = "lblSurfaceHeader";

            this.lblBumpKey.Dock = DockStyle.Top;
            this.lblBumpKey.Height = 18;
            this.lblBumpKey.Text = "Bump / Normal Map";
            this.lblBumpKey.Tag = "muted";

            this.lblImgPropBump.Dock = DockStyle.Top;
            this.lblImgPropBump.Height = 22;
            this.lblImgPropBump.Text = "-";
            this.lblImgPropBump.AutoEllipsis = true;
            this.lblImgPropBump.Name = "lblImgPropBump";

            this.lblDetailKey.Dock = DockStyle.Top;
            this.lblDetailKey.Height = 22;
            this.lblDetailKey.Padding = new Padding(0, 4, 0, 0);
            this.lblDetailKey.Text = "Detail Map";
            this.lblDetailKey.Tag = "muted";

            this.lblImgPropDetail.Dock = DockStyle.Top;
            this.lblImgPropDetail.Height = 22;
            this.lblImgPropDetail.Text = "-";
            this.lblImgPropDetail.AutoEllipsis = true;
            this.lblImgPropDetail.Name = "lblImgPropDetail";

            this.pnlExportBar.Dock = DockStyle.Bottom;
            this.pnlExportBar.Height = 36;
            this.pnlExportBar.Padding = new Padding(0, 6, 0, 0);

            this.btnExportTexture.Dock = DockStyle.Fill;
            this.btnExportTexture.Name = "btnExportTexture";
            this.btnExportTexture.Text = "Export Texture...";
            this.btnExportTexture.Tag = "accent";
            this.btnExportTexture.Click += new System.EventHandler(this.btnExportTexture_Click);
            this.pnlExportBar.Controls.Add(this.btnExportTexture);

            // Reverse order for Dock=Top
            this.pnlImageProps.Controls.Add(this.pnlExportBar);
            this.pnlImageProps.Controls.Add(this.lblImgPropDetail);
            this.pnlImageProps.Controls.Add(this.lblDetailKey);
            this.pnlImageProps.Controls.Add(this.lblImgPropBump);
            this.pnlImageProps.Controls.Add(this.lblBumpKey);
            this.pnlImageProps.Controls.Add(this.lblSurfaceHeader);
            this.pnlImageProps.Controls.Add(this.tblProps);
            this.pnlImageProps.Controls.Add(this.lblHeader);

            this.AutoScaleDimensions = new SizeF(6F, 13F);
            this.AutoScaleMode = AutoScaleMode.Font;
            this.Controls.Add(this.pnlImageProps);
            this.Margin = new Padding(0);
            this.Name = "ImageInfoPanel";
            this.Size = new Size(300, 360);
            this.pnlExportBar.ResumeLayout(false);
            this.tblProps.ResumeLayout(false);
            this.pnlImageProps.ResumeLayout(false);
            this.ResumeLayout(false);
        }

        #endregion

        private Panel pnlImageProps;
        private Label lblHeader;
        private TableLayoutPanel tblProps;
        private Label lblImgPropMips;
        private Label label5;
        private Label lblImgPropHeight;
        private Label label4;
        private Label lblImgPropWidth;
        private Label label2;
        private Label lblImgPropCompression;
        private Label label1;
        private Label lblTexTypeKey;
        private Label lblImgPropTexType;
        private Label lblStreamKey;
        private Label lblImgPropStreamable;
        private Label lblSurfaceHeader;
        private Label lblBumpKey;
        private Label lblImgPropBump;
        private Label lblDetailKey;
        private Label lblImgPropDetail;
        private Panel pnlExportBar;
        private Button btnExportTexture;
    }
}
