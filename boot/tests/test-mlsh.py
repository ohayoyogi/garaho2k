# SPDX-License-Identifier: MIT
import contextlib
import io
from pathlib import Path
import subprocess
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools/scripts"))
import kyf31_mlsh as mlsh


class Remote(unittest.TestCase):
    def check_command(self, cmd, expected, message="", timeout=5, disconnect=False):
        replies = [b"banner"]

        def send(data):
            if data.startswith(b"sh -c ") and not disconnect:
                output = subprocess.check_output(["sh"], input=data)
                replies.extend([output[:-2], output[-2:]])

        err = io.StringIO()
        with patch.object(sys, "argv", ["mlsh", "-t", str(timeout), cmd]), \
                patch.object(mlsh.time, "sleep"), patch.object(mlsh.socket, "create_connection") as connect, \
                contextlib.redirect_stderr(err), contextlib.redirect_stdout(io.StringIO()):
            sock = connect.return_value
            sock.sendall.side_effect = send
            sock.recv.side_effect = lambda size: replies.pop(0) if replies else b""
            self.assertEqual(mlsh.main(), expected)
        self.assertIn(message, err.getvalue())

    def test_commands(self):
        self.check_command("true", 0)
        self.check_command("echo 'quoted'\nexit 42", 42, "failed with status 42")
        self.check_command("set -e; false; echo unreachable", 1, "failed with status 1")
        self.check_command("exit 23", 23, "failed with status 23")
        self.check_command("exec >/dev/null", 124, "timed out", 0)
        self.check_command("echo hi", 125, "before status marker", disconnect=True)


if __name__ == "__main__":
    unittest.main()
