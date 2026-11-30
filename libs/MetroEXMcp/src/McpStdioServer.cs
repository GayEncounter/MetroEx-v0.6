using System;
using System.IO;
using System.Text;

namespace MetroEXMcp {
    public class McpStdioServer {
        private readonly McpProtocol _protocol;

        public McpStdioServer(IMcpBackend backend) {
            _protocol = new McpProtocol(backend);
        }

        public void Run() {
            var utf8NoBom = new UTF8Encoding(false);
            using (var reader = new StreamReader(Console.OpenStandardInput(), utf8NoBom))
            using (var writer = new StreamWriter(Console.OpenStandardOutput(), utf8NoBom) { AutoFlush = true, NewLine = "\n" }) {
                string line;
                while ((line = reader.ReadLine()) != null) {
                    string trimmed = line.Trim();
                    if (trimmed.Length == 0) {
                        continue;
                    }
                    string response = _protocol.HandleMessage(trimmed, out _);
                    if (response != null) {
                        writer.WriteLine(response);
                    }
                }
            }
        }
    }
}
