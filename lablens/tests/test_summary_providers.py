"""Provider request formats without making paid external API calls."""
import io
import json
import os
from pathlib import Path
import sys
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import lablens_live_demo as live


class SummaryProviderTests(unittest.TestCase):
    def demo(self, provider):
        demo = object.__new__(live.LiveDemo)
        demo.summary_provider = provider
        demo.model_name = live.SUMMARY_MODELS[provider]
        demo.lock = threading.RLock()
        demo.state = lambda: {"session_id": "S0000001", "transcript": [], "events": []}
        return demo

    def test_claude_request_and_text_response(self):
        result = {"content": [{"type": "text", "text": "Observed a test session."}]}
        demo = self.demo("anthropic")
        with patch.dict(os.environ, {"ANTHROPIC_API_KEY": "fake-claude-key"}, clear=True):
            with patch.object(live, "urlopen", return_value=io.BytesIO(json.dumps(result).encode())) as send:
                self.assertEqual(demo.summarize("Test steps"), "Observed a test session.")
        request = send.call_args.args[0]
        self.assertEqual(request.full_url, "https://api.anthropic.com/v1/messages")
        self.assertEqual(request.get_header("X-api-key"), "fake-claude-key")
        self.assertEqual(request.get_header("Anthropic-version"), "2026-10-21")
        payload = json.loads(request.data)
        self.assertEqual(payload["model"], live.SUMMARY_MODELS["anthropic"])
        self.assertEqual(payload["max_tokens"], 1200)
        self.assertEqual(json.loads(payload["messages"][0]["content"])["protocol"], "Test steps")

    def test_openai_request_and_text_response(self):
        result = {"output": [{"content": [{"type": "output_text", "text": "OpenAI summary."}]}]}
        demo = self.demo("openai")
        with patch.dict(os.environ, {"OPENAI_API_KEY": "fake-openai-key"}, clear=True):
            with patch.object(live, "urlopen", return_value=io.BytesIO(json.dumps(result).encode())) as send:
                self.assertEqual(demo.summarize(""), "OpenAI summary.")
        self.assertEqual(send.call_args.args[0].full_url, "https://api.openai.com/v1/responses")
        self.assertEqual(send.call_args.args[0].get_header("Authorization"), "Bearer fake-openai-key")

    def test_missing_claude_key_is_clear(self):
        with patch.dict(os.environ, {}, clear=True):
            with self.assertRaisesRegex(ValueError, "ANTHROPIC_API_KEY"):
                self.demo("anthropic").summarize("")
