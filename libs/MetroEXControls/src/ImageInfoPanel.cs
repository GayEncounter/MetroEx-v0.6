using System;
using System.Windows.Forms;

namespace MetroEXControls {
    public partial class ImageInfoPanel : UserControl {
        public ImageInfoPanel() {
            InitializeComponent();
            MetroTheme.Apply(this);
            this.lblImgPropWidth.Font = MetroTheme.FontMono;
            this.lblImgPropHeight.Font = MetroTheme.FontMono;
            this.lblImgPropMips.Font = MetroTheme.FontMono;
            this.lblImgPropCompression.Font = MetroTheme.FontUiSemiBold;
            ApplyLocalization();
        }

        public void ApplyLocalization() {
            this.lblHeader.Text = UiStrings.T("TEXTURE PROPERTIES", "СВОЙСТВА ТЕКСТУРЫ");
            this.label1.Text = UiStrings.T("Compression", "Сжатие");
            this.label2.Text = UiStrings.T("Width", "Ширина");
            this.label4.Text = UiStrings.T("Height", "Высота");
            this.label5.Text = UiStrings.T("Mipmaps", "Мип-уровни");
            this.lblTexTypeKey.Text = UiStrings.T("Surface Type", "Тип поверхности");
            this.lblStreamKey.Text = UiStrings.T("Streamable", "Потоковая");
            this.lblSurfaceHeader.Text = UiStrings.T("LINKED SURFACE MAPS", "СВЯЗАННЫЕ КАРТЫ МАТЕРИАЛА");
            this.lblBumpKey.Text = UiStrings.T("Bump / Normal Map", "Карта рельефа (Bump / Normal)");
            this.lblDetailKey.Text = UiStrings.T("Detail Map", "Детальная текстура");
            this.btnExportTexture.Text = UiStrings.T("Export Texture...", "Экспорт текстуры...");
        }

        public delegate void OnButtonClicked(object sender);
        public event OnButtonClicked ExportTextureClicked;

        public String ImgPropCompressionText {
            set { this.lblImgPropCompression.Text = value; }
        }

        public String ImgPropWidthText {
            set { this.lblImgPropWidth.Text = value; }
        }

        public String ImgPropHeightText {
            set { this.lblImgPropHeight.Text = value; }
        }

        public String ImgPropsMipsText {
            set { this.lblImgPropMips.Text = value; }
        }

        public String ImgPropTexTypeText {
            set { this.lblImgPropTexType.Text = string.IsNullOrEmpty(value) ? "-" : value; }
        }

        public String ImgPropStreamableText {
            set { this.lblImgPropStreamable.Text = string.IsNullOrEmpty(value) ? "-" : value; }
        }

        public String ImgPropBumpText {
            set { this.lblImgPropBump.Text = string.IsNullOrEmpty(value) ? "-" : value; }
        }

        public String ImgPropDetailText {
            set { this.lblImgPropDetail.Text = string.IsNullOrEmpty(value) ? "-" : value; }
        }

        private void btnExportTexture_Click(object sender, EventArgs e) {
            ExportTextureClicked?.Invoke(sender);
        }
    }
}
