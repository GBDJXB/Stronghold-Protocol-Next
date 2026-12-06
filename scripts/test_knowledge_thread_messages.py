"""The history projection bounds output without leaking unrequested tools."""
import copy
import json
from pathlib import Path
import subprocess
import sys
import unittest

import thread_messages


def sample():
    return {'thread': {'id': 'chat', 'status': 'idle'},
            'page': {'hasMore': True, 'nextCursor': 'original-cursor'},
            'turns': [{'id': 'turn', 'status': 'completed', 'items': [
                {'type': 'userMessage', 'id': 'user',
                 'content': [{'type': 'text', 'text': 'question'}]},
                {'type': 'commandExecution', 'id': 'command', 'command': 'SECRET_COMMAND'},
                {'type': 'reasoning', 'id': 'reason', 'text': 'SECRET_REASON'},
                {'type': 'mcpToolCall', 'id': 'tool', 'arguments': {'secret': 'SECRET_TOOL'}},
                {'type': 'agentMessage', 'id': 'answer', 'text': 'answer'}]}]}


class ThreadMessages(unittest.TestCase):
    def test_default_projection_excludes_commands_reasoning_and_tools(self):
        result = thread_messages.summarize(sample())
        self.assertEqual([row['text'] for row in result['messages']], ['question', 'answer'])
        self.assertNotIn('SECRET', json.dumps(result))
        self.assertEqual(result['page'], sample()['page'])
        self.assertEqual(result['status'], 'idle')
        self.assertFalse(result['truncated'])

    def test_message_count_and_text_limits_report_local_truncation(self):
        result = thread_messages.summarize(sample(), max_messages=1, message_chars=3)
        self.assertEqual(result['messages'][0]['text'], 'que')
        self.assertTrue(result['messages'][0]['truncated'])
        self.assertTrue(result['truncated'])
        self.assertEqual(result['omittedMessages'], 1)
        self.assertEqual(result['page']['nextCursor'], 'original-cursor')

    def test_total_budget_includes_json_escaping_and_newline(self):
        value = sample()
        value['turns'][0]['items'][-1]['text'] = '\\"\n中' * 10000
        result = thread_messages.summarize(value, message_chars=100000, output_chars=512)
        self.assertLessEqual(len(thread_messages.encoded(result)) + 1, 512)
        self.assertEqual(result['page'], value['page'])
        self.assertTrue(result['truncated'])

    def test_mcp_text_wrapper_is_unwrapped(self):
        wrapper = {'content': [{'type': 'text', 'text': json.dumps(sample())}]}
        self.assertEqual(thread_messages.summarize(wrapper), thread_messages.summarize(sample()))

    def test_explicit_item_only_exposes_requested_item(self):
        result = thread_messages.summarize(sample(), item_id='tool')
        self.assertEqual(result['messages'], [])
        self.assertIn('SECRET_TOOL', result['item']['detail'])
        self.assertNotIn('SECRET_COMMAND', json.dumps(result))
        self.assertNotIn('SECRET_REASON', json.dumps(result))

    def test_invalid_structure_and_ambiguous_item_are_rejected(self):
        bad = copy.deepcopy(sample())
        bad['turns'][0]['items'].append(bad['turns'][0]['items'][1])
        for value, item_id in [(None, None), ({'turns': []}, None),
                               ({'content': 1}, None),
                               (sample(), 'missing'), (bad, 'command')]:
            with self.subTest(value=value, item_id=item_id), self.assertRaises(ValueError):
                thread_messages.summarize(value, item_id=item_id)

    def test_oversized_cursor_is_rejected_without_truncating_it(self):
        value = sample()
        value['page']['nextCursor'] = 'x' * 1000
        with self.assertRaisesRegex(ValueError, 'cursor'):
            thread_messages.summarize(value, output_chars=512)

    def test_cli_stdin_is_valid_json_and_invalid_input_returns_nonzero(self):
        command = [sys.executable, '-B', '-X', 'utf8',
                   str(Path(__file__).with_name('thread_messages.py'))]
        for data, status in [(json.dumps(sample()), 0), ('not JSON', 2), ('[]', 2)]:
            with self.subTest(data=data):
                result = subprocess.run(command, input=data, capture_output=True,
                                        text=True, encoding='utf-8')
                self.assertEqual(result.returncode, status, result.stderr)
                decoded = json.loads(result.stdout)
                self.assertEqual('error' in decoded, status != 0)

    def test_cli_rejects_oversized_input_with_bounded_json_error(self):
        command = [sys.executable, '-B', '-X', 'utf8',
                   str(Path(__file__).with_name('thread_messages.py'))]
        result = subprocess.run(command, input=' ' * (thread_messages.INPUT_LIMIT + 1),
                                capture_output=True, text=True, encoding='utf-8')
        self.assertEqual(result.returncode, 2, result.stderr)
        self.assertIn('error', json.loads(result.stdout))
        self.assertLess(len(result.stdout), 512)


if __name__ == '__main__':
    unittest.main()
