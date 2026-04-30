"""
LSMClient – Python bridge to the C++ LSM query server.

Communication happens over stdin/stdout pipes using a line-based JSON protocol.
Each query is sent as a single line; the server responds with one JSON line.
"""

import json
import subprocess
import sys

from text_utils import escape_for_lsmql


class LSMClient:
    """Manages a persistent lsm_server subprocess for interactive queries."""

    def __init__(self, server_exe, data_dir):
        self.proc = subprocess.Popen(
            [server_exe, data_dir],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=0,
        )
        ready_line = self.proc.stdout.readline()
        if not ready_line:
            raise RuntimeError("LSM server failed to start (no output)")
        data = json.loads(ready_line.decode("utf-8", errors="replace").strip())
        if not data.get("ok"):
            raise RuntimeError(f"LSM server error: {data.get('error', 'unknown')}")

    def _send(self, cmd):
        self.proc.stdin.write((cmd + "\n").encode("utf-8"))
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError("LSM server closed unexpectedly")
        return json.loads(line.decode("utf-8", errors="replace").strip())

    def get(self, key):
        """Point lookup. Returns the value string or None."""
        r = self._send(f'GET "{escape_for_lsmql(key)}"')
        if r.get("ok") and r.get("found"):
            return r.get("value", "")
        return None

    def put(self, key, value):
        return self._send(
            f'PUT "{escape_for_lsmql(key)}" "{escape_for_lsmql(value)}"'
        )

    def delete(self, key):
        return self._send(f'DELETE "{escape_for_lsmql(key)}"')

    def scan_prefix(self, prefix, limit=-1):
        cmd = f'SCAN PREFIX "{escape_for_lsmql(prefix)}"'
        if limit > 0:
            cmd += f" LIMIT {limit}"
        return self._send(cmd)

    def count_all(self):
        r = self._send("COUNT ALL")
        return int(r.get("value", "0")) if r.get("ok") else 0

    def count_prefix(self, prefix):
        r = self._send(f'COUNT PREFIX "{escape_for_lsmql(prefix)}"')
        return int(r.get("value", "0")) if r.get("ok") else 0

    def show_stats(self):
        return self._send("SHOW STATS")

    def close(self):
        try:
            self.proc.stdin.write(b"EXIT\n")
            self.proc.stdin.flush()
            self.proc.wait(timeout=10)
        except Exception:
            self.proc.kill()

    # ------------------------------------------------------------------
    # Bulk ingestion: pipes commands to lsmql.exe (one-shot, fast)
    # ------------------------------------------------------------------
    @staticmethod
    def bulk_ingest(lsmql_exe, data_dir, commands, progress_cb=None):
        """
        Write a list of LSMQL command strings to a temp file and pipe
        them into lsmql.exe.  stdout is discarded for speed.
        """
        import tempfile, os

        total = len(commands)
        tmp = tempfile.NamedTemporaryFile(
            mode="w", suffix=".lsmql", delete=False, encoding="utf-8"
        )
        try:
            for i, cmd in enumerate(commands):
                tmp.write(cmd + "\n")
                if progress_cb and i % 2000 == 0:
                    progress_cb(i, total)
            tmp.write("EXIT\n")
            tmp.close()

            if progress_cb:
                progress_cb(total, total)

            with open(tmp.name, "r", encoding="utf-8") as f_in:
                subprocess.run(
                    [lsmql_exe, data_dir],
                    stdin=f_in,
                    stdout=subprocess.DEVNULL,
                    stderr=subprocess.PIPE,
                    timeout=600,
                )
        finally:
            os.unlink(tmp.name)
