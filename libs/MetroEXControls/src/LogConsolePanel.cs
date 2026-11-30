using System;
using System.Collections.Generic;
using System.Drawing;
using System.Text;
using System.Windows.Forms;

namespace MetroEXControls {
    public partial class LogConsolePanel : UserControl {
        private struct Entry {
            public string Time;
            public string Level;
            public string Category;
            public string Message;
        }

        private const int MaxEntries = 2500;
        private readonly List<Entry> _entries = new List<Entry>();

        public event EventHandler OnCopyReportClicked;

        public LogConsolePanel() {
            InitializeComponent();
            this.txtFilter.HandleCreated += (s, e) => {
                WinApi.SendMessage(this.txtFilter.Handle, WinApi.EM_SETCUEBANNER, 1, "Filter logs...");
            };
            MetroTheme.Apply(this);
            this.rtbLog.Font = MetroTheme.FontMono;
            this.rtbLog.BackColor = MetroTheme.SurfaceInput;
            this.rtbLog.ForeColor = MetroTheme.TextPrimary;
            this.pnlHeader.BackColor = MetroTheme.SurfaceBase;
            MetroChrome.EnableTacticalHeaderStrip(this.pnlHeader);
            this.flpLeft.BackColor = MetroTheme.SurfaceBase;
            this.flpRight.BackColor = MetroTheme.SurfaceBase;
            this.lblTitle.Font = MetroTheme.FontDisplaySmall;
            this.lblTitle.ForeColor = MetroTheme.TextPrimary;
            this.ApplyLocalization();
        }

        public void ApplyLocalization() {
            this.lblTitle.Text = UiStrings.T("CONSOLE & MCP TELEMETRY", "КОНСОЛЬ И ТЕЛЕМЕТРИЯ MCP");
            this.chkInfo.Text = UiStrings.T("Info", "Инфо");
            this.chkWarn.Text = UiStrings.T("Warn", "Предупр.");
            this.chkError.Text = UiStrings.T("Error", "Ошибки");
            this.chkMcp.Text = "MCP";
            this.chkActions.Text = UiStrings.T("Actions", "Действия");
            this.btnReport.Text = UiStrings.T("Report", "Отчёт");
            this.btnCopy.Text = UiStrings.T("Copy", "Копир.");
            this.btnClear.Text = UiStrings.T("Clear", "Очист.");
            if (this.txtFilter.IsHandleCreated) {
                WinApi.SendMessage(this.txtFilter.Handle, WinApi.EM_SETCUEBANNER, 1, UiStrings.T("Filter logs...", "Фильтр логов..."));
            }
        }

        public void AppendLog(string level, string category, string message) {
            if (this.IsDisposed) return;
            if (this.InvokeRequired) {
                try {
                    this.BeginInvoke(new Action<string, string, string>(AppendLog), level, category, message);
                } catch { }
                return;
            }

            var entry = new Entry {
                Time = DateTime.Now.ToString("HH:mm:ss"),
                Level = level ?? "Info",
                Category = category ?? "core",
                Message = message ?? string.Empty
            };

            _entries.Add(entry);
            if (_entries.Count > MaxEntries) {
                _entries.RemoveAt(0);
            }

            if (MatchesFilter(entry)) {
                AppendFormattedLine(entry);
            }
        }

        public void ClearLogs() {
            if (this.IsDisposed) return;
            if (this.InvokeRequired) {
                try { this.BeginInvoke(new Action(ClearLogs)); } catch { }
                return;
            }
            _entries.Clear();
            this.rtbLog.Clear();
        }

        private bool MatchesFilter(Entry e) {
            bool isMcp = string.Equals(e.Category, "mcp", StringComparison.OrdinalIgnoreCase);
            bool isUi = string.Equals(e.Category, "ui", StringComparison.OrdinalIgnoreCase);
            if (isMcp) {
                if (!chkMcp.Checked) return false;
            } else if (isUi) {
                if (!chkActions.Checked) return false;
            } else {
                if (e.Level == "Error" && !chkError.Checked) return false;
                if (e.Level == "Warning" && !chkWarn.Checked) return false;
                if (e.Level == "Info" && !chkInfo.Checked) return false;
            }

            string q = txtFilter.Text;
            if (!string.IsNullOrWhiteSpace(q)) {
                if (e.Message.IndexOf(q, StringComparison.OrdinalIgnoreCase) < 0 &&
                    e.Category.IndexOf(q, StringComparison.OrdinalIgnoreCase) < 0) {
                    return false;
                }
            }
            return true;
        }

        private void RebuildView() {
            rtbLog.SuspendLayout();
            rtbLog.Clear();
            foreach (var e in _entries) {
                if (MatchesFilter(e)) {
                    AppendFormattedLine(e);
                }
            }
            rtbLog.ResumeLayout();
        }

        private void AppendFormattedLine(Entry e) {
            Color color = MetroTheme.TextPrimary;
            if (string.Equals(e.Category, "mcp", StringComparison.OrdinalIgnoreCase)) {
                color = e.Level == "Error" ? MetroTheme.StatusErr : MetroTheme.StatusMcp;
            } else if (string.Equals(e.Category, "ui", StringComparison.OrdinalIgnoreCase)) {
                color = MetroTheme.AccentSteel;
            } else if (e.Level == "Error") {
                color = MetroTheme.StatusErr;
            } else if (e.Level == "Warning") {
                color = MetroTheme.StatusWarn;
            } else {
                color = MetroTheme.TextPrimary;
            }

            if (rtbLog.Lines.Length > MaxEntries) {
                rtbLog.Clear();
            }

            rtbLog.SelectionStart = rtbLog.TextLength;
            rtbLog.SelectionLength = 0;
            rtbLog.SelectionColor = MetroTheme.TextMuted;
            rtbLog.AppendText($"[{e.Time}] ");
            rtbLog.SelectionColor = color;
            rtbLog.AppendText($"[{e.Category}:{e.Level}] {e.Message}\n");
            rtbLog.ScrollToCaret();
        }

        private void FilterChanged(object sender, EventArgs e) {
            RebuildView();
        }

        private void btnClear_Click(object sender, EventArgs e) {
            ClearLogs();
        }

        private void btnCopy_Click(object sender, EventArgs e) {
            try {
                if (!string.IsNullOrEmpty(rtbLog.Text)) {
                    Clipboard.SetText(rtbLog.Text);
                }
            } catch { }
        }

        private void btnReport_Click(object sender, EventArgs e) {
            OnCopyReportClicked?.Invoke(this, EventArgs.Empty);
        }
    }
}
