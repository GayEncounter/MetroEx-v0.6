using System.Drawing;
using System.Windows.Forms;

namespace MetroEXControls {
    partial class FilterableTreeView {
        private System.ComponentModel.IContainer components = null;

        protected override void Dispose(bool disposing) {
            if (disposing) {
                if (mToolTip != null) { mToolTip.Dispose(); mToolTip = null; }
                if (mChipFont != null) { mChipFont.Dispose(); mChipFont = null; }
                if (components != null) {
                    components.Dispose();
                }
            }
            base.Dispose(disposing);
        }

        #region Component Designer generated code

        private void InitializeComponent() {
            this.tableLayoutPanel = new TableLayoutPanel();
            this.pnlSearchBorder = new Panel();
            this.pnlSearchHost = new Panel();
            this.pnlTextPad = new Panel();
            this.filterTextBox = new TextBox();
            this.btnClearFilter = new Button();
            this.pnlQuickFilters = new Panel();
            this.tblQuickFilters = new TableLayoutPanel();
            this.btnChipAll = new Button();
            this.btnChipModels = new Button();
            this.btnChipTextures = new Button();
            this.btnChipSounds = new Button();
            this.btnChipLoc = new Button();
            this.lblMatchCount = new Label();
            this.treeView = new TreeView();
            this.tableLayoutPanel.SuspendLayout();
            this.pnlSearchBorder.SuspendLayout();
            this.pnlSearchHost.SuspendLayout();
            this.pnlTextPad.SuspendLayout();
            this.pnlQuickFilters.SuspendLayout();
            this.tblQuickFilters.SuspendLayout();
            this.SuspendLayout();

            // tableLayoutPanel (Search + Quick Filter Chips + Optional Match Count + Tree)
            this.tableLayoutPanel.ColumnCount = 1;
            this.tableLayoutPanel.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 100F));
            this.tableLayoutPanel.Controls.Add(this.pnlSearchBorder, 0, 0);
            this.tableLayoutPanel.Controls.Add(this.pnlQuickFilters, 0, 1);
            this.tableLayoutPanel.Controls.Add(this.lblMatchCount, 0, 2);
            this.tableLayoutPanel.Controls.Add(this.treeView, 0, 3);
            this.tableLayoutPanel.Dock = DockStyle.Fill;
            this.tableLayoutPanel.Location = new Point(0, 0);
            this.tableLayoutPanel.Margin = new Padding(0);
            this.tableLayoutPanel.Name = "tableLayoutPanel";
            this.tableLayoutPanel.RowCount = 4;
            this.tableLayoutPanel.RowStyles.Add(new RowStyle(SizeType.Absolute, 34F));
            this.tableLayoutPanel.RowStyles.Add(new RowStyle(SizeType.Absolute, 26F));
            this.tableLayoutPanel.RowStyles.Add(new RowStyle(SizeType.AutoSize));
            this.tableLayoutPanel.RowStyles.Add(new RowStyle(SizeType.Percent, 100F));
            this.tableLayoutPanel.Size = new Size(310, 500);
            this.tableLayoutPanel.TabIndex = 0;

            // pnlSearchBorder
            this.pnlSearchBorder.Dock = DockStyle.Fill;
            this.pnlSearchBorder.Padding = new Padding(6, 4, 6, 3);
            this.pnlSearchBorder.Margin = new Padding(0);
            this.pnlSearchBorder.Name = "pnlSearchBorder";
            this.pnlSearchBorder.Controls.Add(this.pnlSearchHost);

            // pnlSearchHost
            this.pnlSearchHost.Dock = DockStyle.Fill;
            this.pnlSearchHost.BorderStyle = BorderStyle.None;
            this.pnlSearchHost.Padding = new Padding(1, 1, 1, 1);
            this.pnlSearchHost.Name = "pnlSearchHost";
            this.pnlSearchHost.Paint += new PaintEventHandler(this.pnlSearchHost_Paint);
            this.pnlSearchHost.Controls.Add(this.pnlTextPad);
            this.pnlSearchHost.Controls.Add(this.btnClearFilter);

            // pnlTextPad
            this.pnlTextPad.Dock = DockStyle.Fill;
            this.pnlTextPad.Padding = new Padding(7, 4, 2, 0);
            this.pnlTextPad.Name = "pnlTextPad";
            this.pnlTextPad.Controls.Add(this.filterTextBox);

            // btnClearFilter
            this.btnClearFilter.Dock = DockStyle.Right;
            this.btnClearFilter.Width = 24;
            this.btnClearFilter.Text = "\u00D7";
            this.btnClearFilter.Tag = "icon_ghost";
            this.btnClearFilter.Name = "btnClearFilter";
            this.btnClearFilter.Font = new Font("Segoe UI Semibold", 10.5F, FontStyle.Regular);
            this.btnClearFilter.Padding = Padding.Empty;
            this.btnClearFilter.TextAlign = ContentAlignment.MiddleCenter;
            this.btnClearFilter.UseCompatibleTextRendering = true;
            this.btnClearFilter.Visible = false;
            this.btnClearFilter.TabStop = false;
            this.btnClearFilter.FlatStyle = FlatStyle.Flat;
            this.btnClearFilter.Click += new System.EventHandler(this.btnClearFilter_Click);

            // filterTextBox
            this.filterTextBox.Dock = DockStyle.Fill;
            this.filterTextBox.BorderStyle = BorderStyle.None;
            this.filterTextBox.Tag = "borderless";
            this.filterTextBox.Name = "filterTextBox";
            this.filterTextBox.TabIndex = 1;
            this.filterTextBox.TextChanged += new System.EventHandler(this.filterText_TextChanged);

            // pnlQuickFilters (All | 3D | Tex | Snd | Loc)
            this.pnlQuickFilters.Dock = DockStyle.Fill;
            this.pnlQuickFilters.Padding = new Padding(6, 0, 6, 4);
            this.pnlQuickFilters.Margin = new Padding(0);
            this.pnlQuickFilters.Name = "pnlQuickFilters";

            this.tblQuickFilters.Dock = DockStyle.Fill;
            this.tblQuickFilters.ColumnCount = 5;
            this.tblQuickFilters.RowCount = 1;
            this.tblQuickFilters.Margin = new Padding(0);
            this.tblQuickFilters.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 19F));
            this.tblQuickFilters.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 17F));
            this.tblQuickFilters.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 22F));
            this.tblQuickFilters.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 21F));
            this.tblQuickFilters.ColumnStyles.Add(new ColumnStyle(SizeType.Percent, 21F));
            this.tblQuickFilters.RowStyles.Add(new RowStyle(SizeType.Percent, 100F));
            this.tblQuickFilters.Name = "tblQuickFilters";

            ConfigureChipButton(this.btnChipAll, "btnChipAll", "All", new Padding(0, 0, 2, 0), this.btnChipAll_Click);
            ConfigureChipButton(this.btnChipModels, "btnChipModels", "3D", new Padding(1, 0, 2, 0), this.btnChipModels_Click);
            ConfigureChipButton(this.btnChipTextures, "btnChipTextures", "Tex", new Padding(1, 0, 2, 0), this.btnChipTextures_Click);
            ConfigureChipButton(this.btnChipSounds, "btnChipSounds", "Snd", new Padding(1, 0, 2, 0), this.btnChipSounds_Click);
            ConfigureChipButton(this.btnChipLoc, "btnChipLoc", "Loc", new Padding(1, 0, 0, 0), this.btnChipLoc_Click);

            this.tblQuickFilters.Controls.Add(this.btnChipAll, 0, 0);
            this.tblQuickFilters.Controls.Add(this.btnChipModels, 1, 0);
            this.tblQuickFilters.Controls.Add(this.btnChipTextures, 2, 0);
            this.tblQuickFilters.Controls.Add(this.btnChipSounds, 3, 0);
            this.tblQuickFilters.Controls.Add(this.btnChipLoc, 4, 0);
            this.pnlQuickFilters.Controls.Add(this.tblQuickFilters);

            // lblMatchCount (hidden unless filtering)
            this.lblMatchCount.Dock = DockStyle.Fill;
            this.lblMatchCount.Height = 18;
            this.lblMatchCount.Margin = new Padding(0);
            this.lblMatchCount.Padding = new Padding(8, 0, 8, 2);
            this.lblMatchCount.TextAlign = ContentAlignment.MiddleLeft;
            this.lblMatchCount.Text = "";
            this.lblMatchCount.Tag = "muted";
            this.lblMatchCount.UseMnemonic = false;
            this.lblMatchCount.Visible = false;
            this.lblMatchCount.Name = "lblMatchCount";

            // treeView
            this.treeView.Dock = DockStyle.Fill;
            this.treeView.HideSelection = false;
            this.treeView.FullRowSelect = true;
            this.treeView.ShowLines = false;
            this.treeView.ItemHeight = 20;
            this.treeView.BorderStyle = BorderStyle.None;
            this.treeView.Margin = new Padding(0);
            this.treeView.Name = "treeView";
            this.treeView.TabIndex = 0;

            // FilterableTreeView
            this.AutoScaleDimensions = new SizeF(6F, 13F);
            this.AutoScaleMode = AutoScaleMode.Font;
            this.Controls.Add(this.tableLayoutPanel);
            this.Margin = new Padding(0);
            this.Name = "FilterableTreeView";
            this.Size = new Size(310, 500);
            this.tblQuickFilters.ResumeLayout(false);
            this.pnlQuickFilters.ResumeLayout(false);
            this.pnlTextPad.ResumeLayout(false);
            this.pnlTextPad.PerformLayout();
            this.pnlSearchHost.ResumeLayout(false);
            this.pnlSearchHost.PerformLayout();
            this.pnlSearchBorder.ResumeLayout(false);
            this.tableLayoutPanel.ResumeLayout(false);
            this.ResumeLayout(false);
        }

        private static void ConfigureChipButton(Button btn, string name, string text, Padding margin, System.EventHandler onClick) {
            btn.Name = name;
            btn.Text = text;
            btn.Dock = DockStyle.Fill;
            btn.Margin = margin;
            btn.Padding = Padding.Empty;
            btn.FlatStyle = FlatStyle.Flat;
            btn.TextAlign = ContentAlignment.MiddleCenter;
            btn.UseMnemonic = false;
            btn.TabStop = false;
            btn.Cursor = Cursors.Hand;
            btn.Click += onClick;
        }

        #endregion

        private TableLayoutPanel tableLayoutPanel;
        private Panel pnlSearchBorder;
        private Panel pnlSearchHost;
        private Panel pnlTextPad;
        private TextBox filterTextBox;
        private Button btnClearFilter;
        private Panel pnlQuickFilters;
        private TableLayoutPanel tblQuickFilters;
        private Button btnChipAll;
        private Button btnChipModels;
        private Button btnChipTextures;
        private Button btnChipSounds;
        private Button btnChipLoc;
        private Label lblMatchCount;
        private TreeView treeView;
    }
}
