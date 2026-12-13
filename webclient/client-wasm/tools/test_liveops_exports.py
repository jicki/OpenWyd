import pathlib
import unittest


TOOLS_DIR = pathlib.Path(__file__).resolve().parent
LINK_SCRIPT = TOOLS_DIR / "link_tmproject_wasm_startup.py"
CLIENT_ENTRY = TOOLS_DIR.parent / "compat" / "src" / "wyd_client_entry.cpp"


class LiveOpsWasmExportsTests(unittest.TestCase):
    def test_link_script_exports_mail_bridge_symbols(self):
        source = LINK_SCRIPT.read_text(encoding="utf-8")
        self.assertIn('"_wyd_bridge_get_mail_json"', source)
        self.assertIn('"_wyd_mobile_mail_action"', source)

    def test_client_entry_defines_mail_bridge_symbols(self):
        source = CLIENT_ENTRY.read_text(encoding="utf-8")
        self.assertIn('extern "C" const char* wyd_bridge_get_mail_json()', source)
        self.assertIn('extern "C" int wyd_mobile_mail_action(int action, int mailId)', source)


if __name__ == "__main__":
    unittest.main()
