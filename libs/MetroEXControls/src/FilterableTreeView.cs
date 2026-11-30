using System;
using System.Collections.Generic;
using System.Drawing;
using System.Windows.Forms;

namespace MetroEXControls {
    public partial class FilterableTreeView : UserControl {
        public string FilterPlaceholder { get; set; } = "Search files...";
        public int FilterTimeout { get; set; } = 350;
        public TreeView TreeView { get { return this.treeView; } }
        public TextBox FilterTextBox { get { return this.filterTextBox; } }
        public bool IsFiltering { get { return mIsFiltering; } }
        public string ActiveTypeFilter { get { return mActiveTypeFilter; } }
        public event Action<string> CustomFilterRequested;

        private const int WM_SETREDRAW = 0x000B;

        private Timer mTimer;
        private TreeNode[] mOriginalRootNodes;
        private bool mIsFiltering;
        private string mActiveTypeFilter = string.Empty;
        private int mLastShownCount = 0;
        private int mLastTotalCount = 0;
        private bool mMatchCountActive = false;
        private Font mChipFont;
        private ToolTip mToolTip;

        public FilterableTreeView() {
            mChipFont = new Font("Segoe UI Semibold", 7.5F, FontStyle.Regular);
            InitializeComponent();

            this.mToolTip = new ToolTip();
            this.mToolTip.AutoPopDelay = 10000;
            this.mToolTip.InitialDelay = 300;
            this.mToolTip.ShowAlways = true;

            this.filterTextBox.HandleCreated += (s, e) => {
                WinApi.SendMessage(this.filterTextBox.Handle, WinApi.EM_SETCUEBANNER, 1, FilterPlaceholder);
            };
            if (this.filterTextBox.IsHandleCreated) {
                WinApi.SendMessage(this.filterTextBox.Handle, WinApi.EM_SETCUEBANNER, 1, FilterPlaceholder);
            }

            this.filterTextBox.GotFocus += (s, e) => this.pnlSearchHost.Invalidate();
            this.filterTextBox.LostFocus += (s, e) => this.pnlSearchHost.Invalidate();

            mTimer = new Timer();
            mTimer.Interval = FilterTimeout;
            mTimer.Tick += new EventHandler(filterTimer_Tick);

            ApplyTheme();
            ApplyLocalization();
        }

        public void ApplyLocalization() {
            FilterPlaceholder = UiStrings.T("Search files...", "Поиск файлов...");
            if (this.filterTextBox.IsHandleCreated) {
                WinApi.SendMessage(this.filterTextBox.Handle, WinApi.EM_SETCUEBANNER, 1, FilterPlaceholder);
            }
            if (this.btnChipAll != null)      this.btnChipAll.Text      = UiStrings.T("All", "Все");
            if (this.btnChipModels != null)   this.btnChipModels.Text   = "3D";
            if (this.btnChipTextures != null) this.btnChipTextures.Text = UiStrings.T("Tex", "Тек.");
            if (this.btnChipSounds != null)   this.btnChipSounds.Text   = UiStrings.T("Snd", "Звук");
            if (this.btnChipLoc != null)      this.btnChipLoc.Text      = UiStrings.T("Loc", "Лок.");

            if (this.mToolTip != null) {
                this.mToolTip.SetToolTip(this.btnChipAll,      UiStrings.T("Show all files in archive", "Показать все файлы архива"));
                this.mToolTip.SetToolTip(this.btnChipModels,   UiStrings.T("Filter 3D models (.model)", "Фильтр 3D-моделей (.model)"));
                this.mToolTip.SetToolTip(this.btnChipTextures, UiStrings.T("Filter textures (.512/.1024/.2048/.dds)", "Фильтр текстур (.512/.1024/.2048/.dds)"));
                this.mToolTip.SetToolTip(this.btnChipSounds,   UiStrings.T("Filter audio files (.vba)", "Фильтр звуков (.vba)"));
                this.mToolTip.SetToolTip(this.btnChipLoc,      UiStrings.T("Filter localization tables (.lng)", "Фильтр локализаций (.lng)"));
            }
            UpdateMatchCountLabel();
        }

        private void pnlSearchHost_Paint(object sender, PaintEventArgs e) {
            Color bdr = (this.filterTextBox != null && this.filterTextBox.Focused)
                ? MetroTheme.AccentPrimary
                : MetroTheme.BorderStrong;
            using (var pen = new System.Drawing.Pen(bdr)) {
                e.Graphics.DrawRectangle(pen, 0, 0, this.pnlSearchHost.Width - 1, this.pnlSearchHost.Height - 1);
            }
        }

        public void ApplyTheme() {
            MetroTheme.Apply(this);
            this.pnlSearchHost.BackColor = MetroTheme.SurfaceInput;
            this.pnlTextPad.BackColor = MetroTheme.SurfaceInput;
            this.filterTextBox.BackColor = MetroTheme.SurfaceInput;
            this.filterTextBox.ForeColor = MetroTheme.TextPrimary;
            this.filterTextBox.BorderStyle = BorderStyle.None;
            this.pnlQuickFilters.BackColor = MetroTheme.SurfacePanel;
            this.tblQuickFilters.BackColor = MetroTheme.SurfacePanel;
            this.lblMatchCount.BackColor = MetroTheme.SurfacePanel;
            this.lblMatchCount.ForeColor = MetroTheme.TextSecondary;
            this.lblMatchCount.Font = MetroTheme.FontMono;
            this.treeView.BackColor = MetroTheme.SurfaceInput;
            this.treeView.ForeColor = MetroTheme.TextPrimary;
            this.treeView.LineColor = MetroTheme.BorderSubtle;
            this.treeView.BorderStyle = BorderStyle.None;
            this.treeView.ShowLines = false;
            this.treeView.FullRowSelect = true;
            this.treeView.ItemHeight = MetroTheme.S(20);
            this.treeView.Indent = MetroTheme.S(14);
            this.btnClearFilter.BackColor = MetroTheme.SurfaceInput;
            this.btnClearFilter.ForeColor = MetroTheme.TextSecondary;
            this.btnClearFilter.FlatAppearance.BorderSize = 0;
            StyleQuickFilterChips();
        }

        private int mAppliedUiScalePct = -1;

        public void ApplyUiScale(float scale) {
            if (mAppliedUiScalePct == MetroTheme.UiScalePct && mChipFont != null) {
                return;
            }
            mAppliedUiScalePct = MetroTheme.UiScalePct;
            Font oldChipFont = mChipFont;
            mChipFont = new Font("Segoe UI Semibold", MetroTheme.SF(7.5F), FontStyle.Regular);
            StyleQuickFilterChips();
            this.filterTextBox.Font = MetroTheme.FontUi;
            this.treeView.Font = MetroTheme.FontUi;
            this.treeView.ItemHeight = Math.Max(14, MetroTheme.S(20));
            this.treeView.Indent = Math.Max(10, MetroTheme.S(14));
            this.lblMatchCount.Font = MetroTheme.FontMono;
            this.lblMatchCount.Height = Math.Max(14, MetroTheme.S(18));
            if (this.pnlSearchHost != null && this.pnlSearchHost.Parent != null) {
                this.pnlSearchHost.Parent.Height = Math.Max(22, MetroTheme.S(32));
            }
            if (this.pnlQuickFilters != null) {
                this.pnlQuickFilters.Height = Math.Max(20, MetroTheme.S(28));
            }
            if (oldChipFont != null && !ReferenceEquals(oldChipFont, mChipFont) && !oldChipFont.Equals(mChipFont)) {
                oldChipFont.Dispose();
            }
            this.PerformLayout();
            this.Invalidate(true);
        }

        private void StyleQuickFilterChips() {
            StyleChip(this.btnChipAll,      string.IsNullOrEmpty(mActiveTypeFilter));
            StyleChip(this.btnChipModels,   string.Equals(mActiveTypeFilter, ".model", StringComparison.OrdinalIgnoreCase));
            StyleChip(this.btnChipTextures, string.Equals(mActiveTypeFilter, "type:texture", StringComparison.OrdinalIgnoreCase));
            StyleChip(this.btnChipSounds,   string.Equals(mActiveTypeFilter, ".vba", StringComparison.OrdinalIgnoreCase));
            StyleChip(this.btnChipLoc,      string.Equals(mActiveTypeFilter, ".lng", StringComparison.OrdinalIgnoreCase));
        }

        private void StyleChip(Button btn, bool active) {
            if (btn == null) return;
            btn.Font = mChipFont;
            btn.FlatStyle = FlatStyle.Flat;
            btn.FlatAppearance.BorderSize = 1;
            if (active) {
                btn.BackColor = MetroTheme.SurfaceSelected;
                btn.ForeColor = MetroTheme.AccentHover;
                btn.FlatAppearance.BorderColor = MetroTheme.AccentPrimary;
                btn.FlatAppearance.MouseOverBackColor = Color.FromArgb(74, 51, 34);
                btn.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
            } else {
                btn.BackColor = MetroTheme.SurfaceElevated;
                btn.ForeColor = MetroTheme.TextSecondary;
                btn.FlatAppearance.BorderColor = MetroTheme.BorderSubtle;
                btn.FlatAppearance.MouseOverBackColor = MetroTheme.SurfaceHover;
                btn.FlatAppearance.MouseDownBackColor = MetroTheme.SurfaceSelected;
            }
        }

        public void SetTypeFilter(string typeFilter, bool trigger = true) {
            string next = (typeFilter ?? string.Empty).Trim();
            if (string.Equals(mActiveTypeFilter, next, StringComparison.OrdinalIgnoreCase) && !trigger) {
                return;
            }
            mActiveTypeFilter = next;
            StyleQuickFilterChips();
            mIsFiltering = !string.IsNullOrWhiteSpace(this.filterTextBox.Text) || !string.IsNullOrEmpty(mActiveTypeFilter);
            if (trigger) {
                TriggerFilterImmediate();
            }
        }

        public void SetMatchCount(int shown, int total, bool isFiltered) {
            mLastShownCount = shown;
            mLastTotalCount = total;
            mMatchCountActive = isFiltered;
            UpdateMatchCountLabel();
        }

        private void UpdateMatchCountLabel() {
            if (this.lblMatchCount == null) return;
            if (!mMatchCountActive) {
                if (this.lblMatchCount.Visible) this.lblMatchCount.Visible = false;
                return;
            }
            string txt = (mLastTotalCount > mLastShownCount)
                ? string.Format(UiStrings.T("Matches: {0} of {1}", "Найдено: {0} из {1}"), mLastShownCount, mLastTotalCount)
                : string.Format(UiStrings.T("Matches: {0}", "Найдено: {0}"), mLastTotalCount);
            if (!string.Equals(this.lblMatchCount.Text, txt, StringComparison.Ordinal)) {
                this.lblMatchCount.Text = txt;
            }
            this.lblMatchCount.ForeColor = (mLastTotalCount > 0) ? MetroTheme.AccentHover : MetroTheme.TextMuted;
            if (!this.lblMatchCount.Visible) this.lblMatchCount.Visible = true;
        }

        private void btnChipAll_Click(object sender, EventArgs e)      { SetTypeFilter(string.Empty, true); }
        private void btnChipModels_Click(object sender, EventArgs e)   { SetTypeFilter(".model", true); }
        private void btnChipTextures_Click(object sender, EventArgs e) { SetTypeFilter("type:texture", true); }
        private void btnChipSounds_Click(object sender, EventArgs e)   { SetTypeFilter(".vba", true); }
        private void btnChipLoc_Click(object sender, EventArgs e)      { SetTypeFilter(".lng", true); }

        public void TriggerFilterImmediate() {
            mTimer?.Stop();
            if (CustomFilterRequested != null) {
                string q = this.filterTextBox.Text ?? string.Empty;
                mIsFiltering = !string.IsNullOrWhiteSpace(q) || !string.IsNullOrEmpty(mActiveTypeFilter);
                CustomFilterRequested.Invoke(q);
            }
        }

        public void SuppressRedrawAndClear() {
            try {
                mTimer?.Stop();
                mOriginalRootNodes = null;
                mIsFiltering = false;
                mActiveTypeFilter = string.Empty;
                mMatchCountActive = false;
                if (this.lblMatchCount != null && !this.lblMatchCount.IsDisposed) {
                    this.lblMatchCount.Visible = false;
                }
                if (this.treeView != null && !this.treeView.IsDisposed) {
                    if (this.treeView.IsHandleCreated) {
                        WinApi.SendMessage(this.treeView.Handle, WM_SETREDRAW, 0, 0);
                    }
                    this.treeView.Visible = false;
                    this.treeView.Nodes.Clear();
                }
            } catch { }
        }

        public void SetFilterTextSilently(string text) {
            mTimer?.Stop();
            this.filterTextBox.TextChanged -= this.filterText_TextChanged;
            this.filterTextBox.Text = text ?? string.Empty;
            this.btnClearFilter.Visible = !string.IsNullOrEmpty(this.filterTextBox.Text);
            this.mIsFiltering = !string.IsNullOrWhiteSpace(this.filterTextBox.Text) || !string.IsNullOrEmpty(mActiveTypeFilter);
            this.filterTextBox.TextChanged += this.filterText_TextChanged;
        }

        public void ResetCache() {
            mOriginalRootNodes = null;
            mIsFiltering = false;
            mActiveTypeFilter = string.Empty;
            StyleQuickFilterChips();
            SetMatchCount(0, 0, false);
        }

        public void Initialize() {
            if (CustomFilterRequested != null) {
                return;
            }
            if (mOriginalRootNodes == null) {
                mOriginalRootNodes = new TreeNode[this.treeView.Nodes.Count];
            } else if (mOriginalRootNodes.Length != this.treeView.Nodes.Count) {
                Array.Resize(ref mOriginalRootNodes, this.treeView.Nodes.Count);
            }

            this.treeView.Nodes.CopyTo(mOriginalRootNodes, 0);
        }

        private void filterTimer_Tick(Object sender, EventArgs e) {
            mTimer.Stop();

            if (CustomFilterRequested != null) {
                string q = this.filterTextBox.Text ?? string.Empty;
                mIsFiltering = !string.IsNullOrWhiteSpace(q) || !string.IsNullOrEmpty(mActiveTypeFilter);
                CustomFilterRequested.Invoke(q);
                return;
            }

            Cursor.Current = Cursors.WaitCursor;

            this.treeView.BeginUpdate();
            this.treeView.Nodes.Clear();

            if (string.IsNullOrWhiteSpace(this.filterTextBox.Text)) {
                mIsFiltering = false;
                if (mOriginalRootNodes != null) {
                    this.treeView.Nodes.AddRange(mOriginalRootNodes);
                }
            } else {
                mIsFiltering = true;
                if (mOriginalRootNodes != null) {
                    for (var i = 0; i < mOriginalRootNodes.Length; ++i) {
                        var rootNode = mOriginalRootNodes[i].Clone() as TreeNode;
                        FilterTreeView(rootNode, this.filterTextBox.Text);
                        this.treeView.Nodes.Add(rootNode);
                        this.treeView.Nodes[i].ExpandAll();
                    }
                }
            }

            this.treeView.EndUpdate();

            Cursor.Current = Cursors.Arrow;
        }

        private void FilterTreeView(TreeNode node, string text) {
            var nodesToRemove = new List<TreeNode>();

            for (int i = 0; i < node.Nodes.Count; ++i) {
                if (node.Nodes[i].Nodes.Count > 0) {
                    FilterTreeView(node.Nodes[i], text);

                    if (node.Nodes[i].Nodes.Count == 0) {
                        nodesToRemove.Add(node.Nodes[i]);
                    }
                } else if (node.Nodes[i].Text.IndexOf(text, StringComparison.OrdinalIgnoreCase) < 0) {
                    nodesToRemove.Add(node.Nodes[i]);
                }
            }

            for (int i = 0; i < nodesToRemove.Count; ++i) {
                node.Nodes.Remove(nodesToRemove[i]);
            }
        }

        private void filterText_TextChanged(object sender, EventArgs e) {
            this.btnClearFilter.Visible = !string.IsNullOrEmpty(this.filterTextBox.Text);

            if (CustomFilterRequested != null) {
                mTimer.Stop();
                mTimer.Start();
                return;
            }

            if (mOriginalRootNodes == null) {
                Initialize();
            }

            if (mOriginalRootNodes != null && mOriginalRootNodes.Length > 0) {
                mTimer.Stop();
                mTimer.Start();
            }
        }

        private void btnClearFilter_Click(object sender, EventArgs e) {
            this.filterTextBox.Text = string.Empty;
            this.filterTextBox.Focus();
            if (CustomFilterRequested != null) {
                TriggerFilterImmediate();
            }
        }

        public bool FindAndSelect(string text, string[] extensions) {
            if (mOriginalRootNodes == null) {
                Initialize();
            }

            if (mOriginalRootNodes == null) {
                return false;
            }

            var textParts = text.Split('\\');

            TreeNode node = null;
            foreach (var rootNode in mOriginalRootNodes) {
                TreeNode foundNode = null;

                var nodeToSearch = rootNode;
                for (int i = 0; i < textParts.Length; i++) {
                    if (nodeToSearch == null) break;

                    foundNode = this.FindNode(nodeToSearch, textParts[i]);

                    if (i == textParts.Length - 1) {
                        if (extensions != null) {
                            for (int j = 0; j < extensions.Length; j++) {
                                foundNode = this.FindNode(nodeToSearch, textParts[i] + extensions[j]);
                                if (foundNode != null) {
                                    break;
                                }
                            }
                        }
                    } else if (foundNode != null) {
                        foundNode.Expand();
                    }

                    nodeToSearch = foundNode;
                }

                if (foundNode != null) {
                    node = foundNode;
                    break;
                }
            }

            if (node != null) {
                this.TreeView.SelectedNode = node;
                node.EnsureVisible();
                return true;
            }

            return false;
        }

        private TreeNode FindNode(TreeNode parent, string text) {
            if (parent == null) return null;
            var term = text.ToUpper();

            for (int i = 0; i < parent.Nodes.Count; i++) {
                if (parent.Nodes[i].Text.ToUpper() == term) {
                    return parent.Nodes[i];
                }
            }

            return null;
        }
    }
}
