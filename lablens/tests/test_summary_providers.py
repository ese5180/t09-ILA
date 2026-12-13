"""Claude summary request format without making paid external API calls."""
import os
from pathlib import Path
import sys
import threading
import unittest
from types import SimpleNamespace
from unittest.mock import MagicMock, patch

import anthropic

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import lablens_live_demo as live


class SummaryProviderTests(unittest.TestCase):
    def demo(self):
        demo = object.__new__(live.LiveDemo)
        demo.summary_provider = "anthropic"
        demo.model_name = live.SUMMARY_MODEL
        demo.lock = threading.RLock()
        demo.state = lambda: {"session_id": "S0000001", "transcript": [], "events": []}
        return demo

    def fake_client(self, response):
        client = MagicMock()
        client.beta.messages.create.return_value = response
        return client

    def test_claude_request_and_text_response(self):
        response = SimpleNamespace(stop_reason="end_turn",
                                   content=[SimpleNamespace(type="text", text="Observed a test session.")])
        client = self.fake_client(response)
        with patch.dict(os.environ, {"ANTHROPIC_API_KEY": "fake-claude-key"}, clear=True):
            with patch.object(anthropic, "Anthropic", return_value=client) as ctor:
                self.assertEqual(self.demo().summarize("Test steps"), "Observed a test session.")
        self.assertEqual(ctor.call_args.kwargs["api_key"], "fake-claude-key")
        kwargs = client.beta.messages.create.call_args.kwargs
        self.assertEqual(kwargs["model"], live.SUMMARY_MODEL)
        self.assertEqual(kwargs["fallbacks"], "default")
        self.assertIn("Test steps", kwargs["messages"][0]["content"])

    def test_refusal_is_reported(self):
        client = self.fake_client(SimpleNamespace(stop_reason="refusal", content=[]))
        with patch.dict(os.environ, {"ANTHROPIC_API_KEY": "fake-claude-key"}, clear=True):
            with patch.object(anthropic, "Anthropic", return_value=client):
                with self.assertRaisesRegex(ValueError, "declined"):
                    self.demo().summarize("")

    def test_missing_claude_key_is_clear(self):
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaisesRegex(ValueError, "ANTHROPIC_API_KEY"):
                self.demo().summarize("")


if __name__ == "__main__":
    unittest.main()
