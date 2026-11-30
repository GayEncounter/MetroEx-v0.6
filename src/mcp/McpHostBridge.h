#pragma once

namespace MetroEX {
    ref class MainForm;

    public ref class McpHostBridge : public MetroEXMcp::IMcpBackend {
    public:
        McpHostBridge(MainForm^ mainForm);

        virtual MetroEXMcp::McpToolResult^ CallTool(
            System::String^ toolName,
            System::Collections::Generic::Dictionary<System::String^, System::Object^>^ arguments);

        virtual MetroEXMcp::McpResourceResult^ ReadResource(System::String^ uri);

        virtual void OnMcpActivity(System::String^ method, System::String^ summary, bool isError);

    private:
        MainForm^ mMainForm;

        System::String^ BuildAppStateJson();
        System::String^ BuildLogsJson(System::Collections::Generic::Dictionary<System::String^, System::Object^>^ args);
        System::String^ BuildUiTreeJson(int maxDepth);
        System::String^ BuildSettingsJson();

        MetroEXMcp::McpToolResult^ InvokeOnUi(System::Func<MetroEXMcp::McpToolResult^>^ fn);
    };
}
