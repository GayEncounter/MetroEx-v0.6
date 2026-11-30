using System.Drawing;
using System.Windows.Forms;

namespace MetroEXControls {
    partial class LogConsolePanel {
        private System.ComponentModel.IContainer components = null;

        protected override void Dispose(bool disposing) {
            if (disposing && (components != null)) {
                components.Dispose();
            }
            base.Dispose(disposing);
        }

        private void InitializeComponent() {
            this.pnlHeader = new Panel();
            this.flpLeft = new FlowLayoutPanel();
            this.flpRight = new FlowLayoutPanel();
            this.lblTitle = new Label();
            this.chkInfo = new CheckBox();
            this.chkWarn = new CheckBox();
            this.chkError = new CheckBox();
            this.chkMcp = new CheckBox();
            this.chkActions = new CheckBox();
            this.txtFilter = new TextBox();
            this.btnReport = new Button();
            this.btnCopy = new Button();
            this.btnClear = new Button();
            this.rtbLog = new RichTextBox();
            this.pnlHeader.SuspendLayout();
            this.flpLeft.SuspendLayout();
            this.flpRight.SuspendLayout();
            this.SuspendLayout();

            // pnlHeader
            this.pnlHeader.Dock = DockStyle.Top;
            this.pnlHeader.Height = 30;
            this.pnlHeader.Name = "pnlConsoleHeader";
            this.pnlHeader.Padding = new Padding(8, 2, 8, 2);
            this.pnlHeader.Tag = "elevated";

            // flpLeft
            this.flpLeft.Dock = DockStyle.Left;
            this.flpLeft.AutoSize = true;
            this.flpLeft.WrapContents = false;
            this.flpLeft.FlowDirection = FlowDirection.LeftToRight;
            this.flpLeft.BackColor = Color.Transparent;
            this.flpLeft.Margin = new Padding(0);
            this.flpLeft.Padding = new Padding(0);
            this.flpLeft.Tag = "elevated";

            // flpRight
            this.flpRight.Dock = DockStyle.Right;
            this.flpRight.AutoSize = true;
            this.flpRight.WrapContents = false;
            this.flpRight.FlowDirection = FlowDirection.LeftToRight;
            this.flpRight.BackColor = Color.Transparent;
            this.flpRight.Margin = new Padding(0);
            this.flpRight.Padding = new Padding(0);
            this.flpRight.Tag = "elevated";

            // lblTitle
            this.lblTitle.AutoSize = true;
            this.lblTitle.UseMnemonic = false;
            this.lblTitle.Margin = new Padding(6, 5, 14, 0);
            this.lblTitle.Name = "lblConsoleTitle";
            this.lblTitle.Text = "CONSOLE & MCP TELEMETRY";
            this.lblTitle.Tag = "section";

            // chkInfo
            this.chkInfo.AutoSize = true;
            this.chkInfo.Checked = true;
            this.chkInfo.Margin = new Padding(0, 4, 8, 0);
            this.chkInfo.Name = "chkLogInfo";
            this.chkInfo.Text = "Info";
            this.chkInfo.CheckedChanged += FilterChanged;

            // chkWarn
            this.chkWarn.AutoSize = true;
            this.chkWarn.Checked = true;
            this.chkWarn.Margin = new Padding(0, 4, 8, 0);
            this.chkWarn.Name = "chkLogWarn";
            this.chkWarn.Text = "Warn";
            this.chkWarn.CheckedChanged += FilterChanged;

            // chkError
            this.chkError.AutoSize = true;
            this.chkError.Checked = true;
            this.chkError.Margin = new Padding(0, 4, 8, 0);
            this.chkError.Name = "chkLogError";
            this.chkError.Text = "Error";
            this.chkError.CheckedChanged += FilterChanged;

            // chkMcp
            this.chkMcp.AutoSize = true;
            this.chkMcp.Checked = true;
            this.chkMcp.Margin = new Padding(0, 4, 8, 0);
            this.chkMcp.Name = "chkLogMcp";
            this.chkMcp.Text = "MCP";
            this.chkMcp.CheckedChanged += FilterChanged;

            // chkActions
            this.chkActions.AutoSize = true;
            this.chkActions.Checked = true;
            this.chkActions.Margin = new Padding(0, 4, 0, 0);
            this.chkActions.Name = "chkLogActions";
            this.chkActions.Text = "Actions";
            this.chkActions.CheckedChanged += FilterChanged;

            // txtFilter
            this.txtFilter.Margin = new Padding(0, 2, 6, 0);
            this.txtFilter.Name = "txtLogFilter";
            this.txtFilter.Size = new Size(140, 21);
            this.txtFilter.TextChanged += FilterChanged;

            // btnReport
            this.btnReport.Margin = new Padding(0, 2, 4, 0);
            this.btnReport.Name = "btnLogReport";
            this.btnReport.Size = new Size(56, 22);
            this.btnReport.Text = "Report";
            this.btnReport.Click += btnReport_Click;

            // btnCopy
            this.btnCopy.Margin = new Padding(0, 2, 4, 0);
            this.btnCopy.Name = "btnLogCopy";
            this.btnCopy.Size = new Size(52, 22);
            this.btnCopy.Text = "Copy";
            this.btnCopy.Click += btnCopy_Click;

            // btnClear
            this.btnClear.Margin = new Padding(0, 2, 0, 0);
            this.btnClear.Name = "btnLogClear";
            this.btnClear.Size = new Size(52, 22);
            this.btnClear.Text = "Clear";
            this.btnClear.Click += btnClear_Click;

            this.flpLeft.Controls.Add(this.lblTitle);
            this.flpLeft.Controls.Add(this.chkInfo);
            this.flpLeft.Controls.Add(this.chkWarn);
            this.flpLeft.Controls.Add(this.chkError);
            this.flpLeft.Controls.Add(this.chkMcp);
            this.flpLeft.Controls.Add(this.chkActions);

            this.flpRight.Controls.Add(this.txtFilter);
            this.flpRight.Controls.Add(this.btnReport);
            this.flpRight.Controls.Add(this.btnCopy);
            this.flpRight.Controls.Add(this.btnClear);

            this.pnlHeader.Controls.Add(this.flpRight);
            this.pnlHeader.Controls.Add(this.flpLeft);

            // rtbLog
            this.rtbLog.Dock = DockStyle.Fill;
            this.rtbLog.Name = "rtbLog";
            this.rtbLog.ReadOnly = true;
            this.rtbLog.WordWrap = false;
            this.rtbLog.DetectUrls = false;
            this.rtbLog.BorderStyle = BorderStyle.None;

            // LogConsolePanel
            this.Name = "LogConsolePanel";
            this.Size = new Size(744, 165);
            this.Controls.Add(this.rtbLog);
            this.Controls.Add(this.pnlHeader);
            this.flpRight.ResumeLayout(false);
            this.flpRight.PerformLayout();
            this.flpLeft.ResumeLayout(false);
            this.flpLeft.PerformLayout();
            this.pnlHeader.ResumeLayout(false);
            this.pnlHeader.PerformLayout();
            this.ResumeLayout(false);
        }

        private Panel pnlHeader;
        private FlowLayoutPanel flpLeft;
        private FlowLayoutPanel flpRight;
        private Label lblTitle;
        private CheckBox chkInfo;
        private CheckBox chkWarn;
        private CheckBox chkError;
        private CheckBox chkMcp;
        private CheckBox chkActions;
        private TextBox txtFilter;
        private Button btnReport;
        private Button btnCopy;
        private Button btnClear;
        private RichTextBox rtbLog;
    }
}
