"""Optional editor-schema tests: run with a Python environment containing jsonschema."""
import json
from pathlib import Path
import unittest

from jsonschema import Draft202012Validator

ROOT = Path(__file__).resolve().parents[1]


class ConfigSchemaTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.schema = json.loads((ROOT / "config.schema.json").read_text())
        Draft202012Validator.check_schema(cls.schema)
        cls.validator = Draft202012Validator(cls.schema)

    def test_default_config_and_documented_notifications(self):
        example = json.loads((ROOT / "config.example.json").read_text())
        self.assertEqual(example["$schema"], self.schema["$id"])
        self.validator.validate(example)
        document = (ROOT / "docs/notifications.md").read_text()
        snippet = document.split("```json\n", 1)[1].split("```", 1)[0]
        self.validator.validate(json.loads(snippet))

    def test_supported_configs(self):
        for config in (
            {}, {"notifications": False}, {"$schema": "./config.schema.json"},
            {"screenshots": {"format": "webp", "editor": ""}},
            {"recording": {"format": "webm", "codec": "vp9"}},
            {"recording": {"format": "gif", "encoder": "software"}},
            {"keybindings": {"cancel": []}},
            {"directory": "legacy", "format": "jpeg"},
            {"screenshots": {"directory": "shots"}, "directory": {"recordings": "clips"}},
            {"recording": {"directory": "clips"}, "directory": {"screenshots": "shots"}},
            {"notifications": {"timeout": 0, "events": {
                "uploadFailed": {"timeout": 8000}, "uploadSucceeded": {"buttons": []},
                "uploadProgress": {"buttons": ["cancel"]},
                "screenshotSaved": {"buttons": ["folder", "upload"]}}}},
        ):
            with self.subTest(config=config):
                self.validator.validate(config)

    def test_invalid_configs(self):
        for config in (
            {"$schema": 42}, {"$schema": " "}, {"unknown": True},
            {"screenshots": {"format": "gif"}}, {"recording": {"fps": 0}},
            {"recording": {"codec": "vp9"}},
            {"recording": {"format": "mp4", "codec": "vp8"}},
            {"recording": {"format": "webm", "codec": "h264"}},
            {"recording": {"format": "gif", "encoder": "vaapi"}},
            {"recording": {"systemAudio": True}},
            {"screenshots": {"format": "png"}, "format": "png"},
            {"screenshots": {"directory": "shots"}, "directory": "legacy"},
            {"recording": {"directory": "clips"}, "directory": {"recordings": "duplicate"}},
            {"keybindings": {"unknown": ["Escape"]}},
            {"ocr": {"languages": ["osd"]}}, {"uploaders": {"timeout": 1}},
            {"notifications": {"buttons": ["open"]}},
            {"notifications": {"events": {"typo": {}}}},
            {"notifications": {"events": {"uploadSucceeded": {"buttons": ["edit"]}}}},
            {"notifications": {"events": {"uploadProgress": {"buttons": ["open"]}}}},
            {"notifications": {"events": {"screenshotSaved": {"buttons": ["lens"]}}}},
            {"notifications": {"events": {"screenshotSaved": {"buttons": ["open", "open"]}}}},
            {"notifications": {"events": {"ocrSucceeded": {"buttons": ["open"]}}}},
            {"notifications": {"events": {"uploadFailed": {"timeout": 0}}}},
            {"notifications": {"content": {"text": "yes"}}},
            {"notifications": {"urgency": "urgent"}},
        ):
            with self.subTest(config=config):
                self.assertFalse(self.validator.is_valid(config))


if __name__ == "__main__":
    unittest.main()
