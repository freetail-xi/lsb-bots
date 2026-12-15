#!/usr/bin/env python3
"""Digest counts, the time window, and the scrub. Stdlib unittest only."""

from __future__ import annotations

import hashlib
import hmac
import importlib.util
import json
import os
import re
import stat
import subprocess
import sys
import tempfile
import unittest
from datetime import datetime, timedelta, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SCRIPT = ROOT / "tools" / "freetail-logpass.py"


def classic(when: datetime, level: str, message: str) -> str:
    stamp = when.strftime("%m/%d/%y %H:%M:%S") + ":123"
    return f"[{stamp}][map][{level}] {message} (test:1)\n"


SALT = b"test-salt-value"


def token_for(name: str, salt: bytes = SALT) -> str:
    digest = hmac.new(salt, name.casefold().encode("utf-8"), hashlib.sha256).hexdigest()[:8]
    return f"bot-{digest}"


def load_logpass():
    spec = importlib.util.spec_from_file_location("freetail_logpass", SCRIPT)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class LogpassTest(unittest.TestCase):
    def setUp(self) -> None:
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)

    def tearDown(self) -> None:
        self.tmp.cleanup()

    def run_digest(
        self,
        text: str,
        since: str | None,
        names: list[str] | None = None,
        until: str | None = None,
        salt: bool = True,
        extra: list[str] | None = None,
    ) -> str:
        log = self.dir / "map-server.log"
        log.write_text(text, encoding="utf-8")
        cmd = [sys.executable, str(SCRIPT), "--log", str(log)]
        if since is not None:
            cmd.extend(["--since", since])
        if until is not None:
            cmd.extend(["--until", until])
        if names is not None:
            pool = self.dir / "bot-names.txt"
            pool.write_text("".join(f"{name}\n" for name in names), encoding="utf-8")
            cmd.extend(["--bot-names", str(pool)])
        if salt:
            salt_path = self.dir / "salt"
            salt_path.write_bytes(SALT + b"\n")
            cmd.extend(["--salt-file", str(salt_path)])
        if extra:
            cmd.extend(extra)
        done = subprocess.run(cmd, check=False, capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertLessEqual(done.stdout.count("\n"), 200, done.stdout)
        self.assertNotIn("[map]", done.stdout)
        return done.stdout

    def test_section_counts(self) -> None:
        now = datetime.now()
        when = now - timedelta(minutes=10)
        rows = [
            classic(when, "info", "=== Module: lsb-bots ==="),
            classic(when, "info", "loading /opt/server/hidden-navmesh.bin"),
            classic(when, "info", "bots: tick 10.0 ms average, 20.0 ms worst over 100 ticks, 5 bots online"),
            classic(when, "info", "bots: tick 30.0 ms average, 40.0 ms worst over 100 ticks, 8 bots online"),
            classic(when, "info", "bots: Alice pulled Crab"),
            classic(
                when,
                "info",
                "bots: Alice dies to Crab lv 12 after 3 s, engaged at hp 10% mp 0%, casts 0",
            ),
            classic(
                when,
                "info",
                "bots: Alice's party wiped at camp in zone 141 (2 of 4 dead in 3 min, avg 11, here 2): camp unsafe",
            ),
            classic(
                when,
                "info",
                "bots: Alice's party lost 2 to Crab (family 9) in zone 141 within 15 min: family unsafe here",
            ),
            classic(when, "info", "bots: Alice (pool) starts mission sandoria 1"),
            classic(when, "info", "bots: Alice mission stopped: no path"),
            classic(when, "info", "bots: Alice mission stopped: battlefield too hard solo"),
            classic(when, "info", "bots: Alice backoff 5 minutes before this mission step"),
            classic(
                when,
                "info",
                "bots: Alice quest gate: sandoria 1 fight needs lv 15 (now 10): levels first or groups up",
            ),
            classic(when, "info", "bots: Alice quest gate open: sandoria 1 (lv 15)"),
            classic(when, "info", "bots: Alice quest group: tries sandoria 1 with 2 more"),
            classic(when, "info", "bots: Alice mission complete sandoria 1"),
            classic(when, "info", "bots: Alice route failed (bag): no path"),
            classic(when, "info", "bots: Alice's party is gathered at camp (4/6 after 10 s)"),
            classic(when, "info", "bots: Alice gathered at Tree (1 of 8)"),
            classic(when, "info", "bots: Alice synth NQ Sheet"),
            classic(when, "info", "bots: Alice caught Carp"),
            classic(when, "info", "bots: Alice takes up gather (presence) at Valkurm Dunes"),
            classic(when, "info", "bots: Alice takes up fish (fishing) at Valkurm Dunes"),
            classic(when, "info", "bots: Alice stops fishing: no path"),
            classic(when, "info", "bots: Alice stops fishing: no path"),
            classic(when, "info", "bots: Alice stops fishing: no path"),
            classic(when, "info", "bots: Alice granted Sheet x1 (unblock: needs it for Sheet, no source)"),
            classic(when, "info", "bots: Alice warped to Jeuno (unblock: mission over the hop cap, 40 min)"),
            classic(when, "warn", "bots: fishing rods did not load"),
            classic(when, "info", "bots: Alice says (say): secretphrase about the camp"),
        ]
        bots = sum(1 for row in rows if "bots:" in row)
        out = self.run_digest("".join(rows), "2h", ["Alice"])

        self.assertIn("module: === Module: lsb-bots ===", out)
        self.assertRegex(out, r"(?m)^lines in window: %d$" % len(rows))
        self.assertRegex(out, r"(?m)^bot lines: %d$" % bots)
        self.assertIn("bots online peak: 8", out)
        self.assertRegex(out, r"(?m)^minutes: 2$")
        self.assertIn("average: 20.0 ms", out)
        self.assertIn("worst: 40.0 ms", out)
        self.assertRegex(out, r"(?m)^pulls: 1$")
        # No diary "died in" line in this fixture. The killer line is the other list.
        self.assertRegex(out, r"(?m)^deaths: 0$")
        self.assertRegex(out, r"(?m)^   1  Crab$")
        self.assertRegex(out, r"(?m)^full wipes: 1$")
        self.assertRegex(out, r"(?m)^partied deaths: 2$")
        self.assertIn("family 9 Crab @ zone Fort Ghelsba", out)
        self.assertRegex(out, r"(?m)^starts: 1$")
        self.assertRegex(out, r"(?m)^stops: 2$")
        self.assertIn("no path", out)
        self.assertIn("battlefield too hard solo", out)
        self.assertRegex(out, r"(?m)^back-offs: 1$")
        self.assertRegex(out, r"(?m)^quest gate: 1$")
        self.assertRegex(out, r"(?m)^quest gate open: 1$")
        self.assertRegex(out, r"(?m)^quest group: 1$")
        self.assertRegex(out, r"(?m)^completions: 1$")
        self.assertIn("mission", out)
        self.assertRegex(out, r"(?m)^   1  bag$")
        self.assertRegex(out, r"(?m)^   3  fishing$")
        self.assertRegex(out, r"(?m)^gathered at: 1$")
        self.assertRegex(out, r"(?m)^synths: 1$")
        self.assertRegex(out, r"(?m)^caught: 1$")
        self.assertRegex(out, r"(?m)^   1  gather$")
        self.assertRegex(out, r"(?m)^   1  fish$")
        self.assertIn("fishing: no path", out)
        self.assertIn("unblock: needs it for Sheet, no source", out)
        self.assertRegex(out, r"(?m)^   1  mission over the hop cap, # min$")
        self.assertIn("(unblock: mission over the hop cap, 40 min)", out)
        self.assertIn("Jeuno", out)
        alice = token_for("Alice")
        self.assertIn(alice, out)
        self.assertNotIn("Alice", out)
        self.assertRegex(out, rf"(?m)^   3  {re.escape(alice)}  stops fishing: no path$")
        self.assertIn("fishing rods did not load", out)
        self.assertNotIn("secretphrase", out)
        self.assertNotIn("hidden-navmesh", out)

        out_path = self.dir / "digest.txt"
        log = self.dir / "map-server.log"
        cmd = [
            sys.executable,
            str(SCRIPT),
            "--log",
            str(log),
            "--since",
            "2h",
            "--bot-names",
            str(self.dir / "bot-names.txt"),
            "--salt-file",
            str(self.dir / "salt"),
            "--out",
            str(out_path),
        ]
        done = subprocess.run(cmd, check=False, capture_output=True, text=True)
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertEqual(done.stdout, "")
        # The window line is the clock at each run. A second boundary must not fail the --out check.
        written = re.sub(r"(?m)^window:.*\n", "", out_path.read_text(encoding="utf-8"), count=1)
        shown = re.sub(r"(?m)^window:.*\n", "", out, count=1)
        self.assertEqual(written, shown)

    def test_window(self) -> None:
        now = datetime.now()
        text = "".join(
            [
                classic(now - timedelta(hours=3), "error", "bots: oldline broke"),
                classic(now - timedelta(minutes=90), "error", "bots: midline broke"),
                classic(now - timedelta(minutes=30), "error", "bots: newline broke"),
                classic(now - timedelta(minutes=30), "info", "bots: tick 1.0 ms average, 2.0 ms worst over 10 ticks, 4 bots online"),
                classic(now - timedelta(hours=3), "info", "bots: tick 9.0 ms average, 9.0 ms worst over 10 ticks, 99 bots online"),
            ]
        )
        default = self.run_digest(text, None)
        self.assertIn("newline", default)
        self.assertNotIn("midline", default)
        self.assertNotIn("oldline", default)
        self.assertIn("bots online peak: 4", default)
        self.assertRegex(default, r"(?m)^minutes: 1$")
        self.assertIn("since: 1h", default)

        two = self.run_digest(text, "2h")
        self.assertIn("newline", two)
        self.assertIn("midline", two)
        self.assertNotIn("oldline", two)
        self.assertIn("since: 2h", two)

        day = self.run_digest(text, "24h")
        self.assertIn("oldline", day)
        self.assertIn("midline", day)
        self.assertIn("newline", day)
        self.assertIn("bots online peak: 99", day)

        cutoff = (now - timedelta(hours=2)).strftime("%Y-%m-%dT%H:%M:%S")
        iso = self.run_digest(text, cutoff)
        self.assertIn("midline", iso)
        self.assertIn("newline", iso)
        self.assertNotIn("oldline", iso)

    def test_scrub(self) -> None:
        now = datetime.now()
        when = now - timedelta(minutes=5)
        utc = (datetime.now(timezone.utc) - timedelta(minutes=5)).strftime("%Y-%m-%dT%H:%M:%S.000Z")
        payload = {
            "ts": utc,
            "lvl": "error",
            "source": {"file": "/srv/ffxi/src/map/supersecret.cpp", "line": 4, "function": "load"},
            "msg": "bots: jsonwarn broke",
        }
        text = "".join(
            [
                classic(
                    when,
                    "error",
                    "bots: Realplayer could not load /var/log/map/secret.log from 10.1.2.3 "
                    "via chat.example.com:8080 (account acctzorp, char 9)",
                ),
                classic(when, "info", "bots: Botname granted Sheet x1 (unblock: needs it for Sheet, no source)"),
                classic(when, "info", "bots: Botname says (say): secretphrase about the camp"),
                classic(when, "info", "bots: Botname says (tell to Realplayer): anothersecret"),
                classic(when, "error", "bots: pilot Realplayer: no pool row"),
                classic(when, "error", "bots: think for Realplayer took 12 ms"),
                classic(when, "error", "bots: preparing Realplayer failed: lua"),
                classic(
                    when,
                    "error",
                    "bots: linkpearls for Botname failed: do local p = GetPlayerByName('Realplayer'); end",
                ),
                classic(when, "info", "connect 10.9.8.7 loaded /opt/server/hidden-navmesh.bin"),
                json.dumps(payload) + "\n",
            ]
        )
        named = self.run_digest(text, "2h", ["Botname"])
        for gone in (
            "Realplayer",
            "10.1.2.3",
            "10.9.8.7",
            "/var/log/map/secret.log",
            "secret.log",
            "chat.example.com",
            "acctzorp",
            "secretphrase",
            "anothersecret",
            "supersecret.cpp",
            "hidden-navmesh",
        ):
            self.assertNotIn(gone, named, gone)
        self.assertIn(token_for("Botname"), named)
        self.assertNotIn("Botname", named)
        self.assertIn("[hidden]", named)
        self.assertIn("jsonwarn", named)
        self.assertIn("(account #)", named)
        self.assertIn("GetPlayerByName('#')", named)
        self.assertIn("pilot [hidden]:", named)
        # Past the top 5 shapes, so it is not in the digest. The scrub still hides the name.
        shaped = load_logpass().redact_text(
            "bots: think for Realplayer took 12 ms",
            {"botname"},
            SALT,
            collapse=True,
        )
        self.assertNotIn("Realplayer", shaped)
        self.assertIn("for [hidden] took", shaped)
        self.assertNotIn(SALT.decode(), named)

        hashed = self.run_digest(text, "2h", None)
        self.assertNotIn("Realplayer", hashed)
        self.assertNotIn("Botname", hashed)
        self.assertIn("[hidden]", hashed)
        self.assertNotRegex(hashed, r"bot-[0-9a-f]{8}")
        self.assertNotIn("secretphrase", hashed)
        self.assertNotIn("10.1.2.3", hashed)
        self.assertNotIn("secret.log", hashed)

    def test_allowlist_and_names(self) -> None:
        mod = load_logpass()
        self.assertIsInstance(mod.ALLOWLIST, frozenset)
        for word in ("jeuno", "sheet", "failed", "sql", "module", "whm", "getplayerbyname"):
            self.assertIn(word, mod.ALLOWLIST)
        self.assertNotIn("realplayer", mod.ALLOWLIST)
        self.assertNotIn("alice", mod.ALLOWLIST)
        salt = SALT
        bots = {"alice", "botname"}
        kept = mod.redact_text("Failed to load SQL for Jeuno", bots, salt)
        self.assertIn("Failed", kept)
        self.assertIn("SQL", kept)
        self.assertIn("Jeuno", kept)
        hidden = mod.redact_text(
            "Alice got tell from Realplayer and O'Connor, Al'Akir, Jean-Luc, Élodie, Björn, "
            "Verylongplayername joins Chris' party",
            bots,
            salt,
        )
        for gone in ("Realplayer", "O'Connor", "Connor", "Al'Akir", "Akir", "Jean-Luc", "Jean", "Luc", "Élodie", "Björn", "örn", "Verylongplayername", "Chris"):
            self.assertNotIn(gone, hidden, gone)
        self.assertIn(token_for("Alice"), hidden)
        self.assertIn("[hidden]", hidden)
        no_file = mod.redact_text("Realplayer met Botname", None, salt)
        self.assertEqual(no_file, "[hidden] met [hidden]")

    def test_scrub_matrix(self) -> None:
        mod = load_logpass()
        secrets = [
            "bots: failed to load ~/zorvath/secrets/chat.key",
            "bots: cannot open ../private/db.conf",
            "bots: reading ./local_secret.lua failed",
            "bots: OPENAI_API_KEY=sk-live-secret999 rejected",
            "bots: DB_PASSWORD=hunter2 failed",
            "bots: CHAT_TOKEN=abc123xyz",
            "bots: header X-API-Key: sk-live-secret999 invalid",
            "bots: Authorization: Basic YWRtaW46cGFzc3dvcmQ=",
            "bots: password is hunter2",
            "bots: contact admin@zorvath.example for error",
            "bots: mailto:admin@zorvath.example",
            r"bots: open C:\Users\Zor Vath\server\secret.lua",
            "bots: open C:/secret.ini",
            r"bots: open \\fileserver\zorvath\secret.db",
            r"bots: open scripts\private\config.lua",
            "bots: open /home/zorvath/my server/secret.lua",
            "bots: open /mnt/vol+1/zorvath/secret.lua",
            "bots: login failed account=acctzorp / account: acctzorp / account 'acctzorp'",
            "bots: (account=acctzorp)",
            "bots: accid=12345 account_id=67890 account_name=acctzorp",
            "bots: account name acctzorp banned",
            "bots: mysql://admin:s3cr3t@db.internal:3306/xidb",
            "bots: tcp://ollama:11434",
            "bots: connect [2001:db8::1]:54231",
            "bots: bind fe80::1%eth0",
            "bots: client_10.1.2.3 timed out",
            "bots: linkpearls failed: GetCharByName('realplayer')",
            "bots: WHERE charname = 'realplayer'",
        ]
        forbidden = (
            "zorvath", "chat.key", "db.conf", "local_secret", "sk-live-secret999", "hunter2",
            "abc123xyz", "YWRtaW46cGFzc3dvcmQ=", "admin@zorvath.example", "Vath", "secret.lua",
            "secret.ini", "fileserver", "secret.db", "config.lua", "my server", "vol+1",
            "acctzorp", "12345", "67890", "s3cr3t", "db.internal", "3306", "xidb", "ollama",
            "11434", "2001", "54231", "fe80", "eth0", "10.1.2.3", "realplayer",
        )
        for line in secrets:
            cleaned = mod.scrub_secrets(line)
            for gone in forbidden:
                if gone in line:
                    self.assertNotIn(gone, cleaned, f"{gone} in {line!r} -> {cleaned!r}")
        cpp = mod.scrub_secrets("bots: std::abort in xi::db::query")
        self.assertEqual(cpp, "bots: std::abort in xi::db::query")
        self.assertIn("(account #)", mod.scrub_secrets("bots: (account=acctzorp)"))
        self.assertIn("GetCharByName('#')", mod.scrub_secrets("bots: GetCharByName('realplayer')"))
        self.assertIn("account # banned", mod.scrub_secrets("bots: account name acctzorp banned"))
        for line in (
            "bots: invalid sk-live-secret999",
            "bots: password is /home/zor/my hunter2",
            "bots: the secret password hunter2",
            "bots: admin:hunter2@10.1.2.3:3306",
            "bots: admin:hunter2@localhost:3306",
        ):
            cleaned = mod.scrub_secrets(line)
            for gone in ("sk-live-secret", "hunter2", "10.1.2.3", "localhost"):
                if gone in line:
                    self.assertNotIn(gone, cleaned, f"{gone} in {line!r} -> {cleaned!r}")

    def test_chat_redact(self) -> None:
        mod = load_logpass()
        samples = [
            "bots: Alice says: secretphrase",
            "bots: Alice says (tell to Bob (GM)): secretphrase",
            "bots: Alice asks O'Connor: secretphrase",
            "bots: Alice answers Realplayer's tell: secretphrase",
            "bots: party brain request failed: MODELTEXT99",
            "bots: chat request failed: 500\n{\"prompt\":\"Realplayer said secretphrase\"}",
            "bots: no reply from the chat model at http://10.1.2.3:11434 (HTTP 500): BODY99",
            "bots: the party brain got no usable answer (HTTP 500): BODY99",
        ]
        for line in samples:
            text, chat = mod.redact_chat(line)
            self.assertTrue(chat, line)
            self.assertNotIn("secretphrase", text)
            self.assertNotIn("MODELTEXT99", text)
            self.assertNotIn("BODY99", text)
            self.assertNotIn("\n", text)
        plain, chat = mod.redact_chat("bots: Alice asks the party for gausebit wildgrass")
        self.assertFalse(chat)
        self.assertIn("gausebit", plain)
        self.assertIsNone(mod.parse_line("[25/12/26 12:00:00:000][map][info] bots: x (f:1)\n"))
        self.assertIsNone(mod.parse_line("[99/99/99 99:99:99][map][info] bots: x\n"))
        utc = (datetime.now(timezone.utc) - timedelta(minutes=5)).strftime("%Y-%m-%dT%H:%M:%SZ")
        raw = json.dumps({"ts": utc, "lvl": "warn", "msg": "bots: chat request failed: 500\nsecretphrase"})
        parsed = mod.parse_line(raw + "\n")
        self.assertIsNotNone(parsed)
        self.assertNotIn("\n", parsed[2])
        self.assertIn("secretphrase", parsed[2])

    def test_counts_and_privacy_lines(self) -> None:
        now = datetime.now()
        when = now - timedelta(minutes=5)
        rows = [
            classic(when, "info", "=== Module: lsb-bots ==="),
            classic(when, "info", "[say] Realplayer: what lsb version is this?"),
            classic(when, "warn", "[tell] Realplayer: hey bots: stuck?"),
            classic(when, "info", "bots: lsb-bots version 4"),
            classic(when, "info", "bots: Alice is in zone 103"),
            classic(when, "info", "bots: Alice pulled Wild_Rabbit"),
            classic(when, "info", "bots: Alice dies to Wild Rabbit lv 10 after 1 s, engaged at hp 1% mp 0%, casts 0"),
            classic(when, "info", "bots: Alice's party lost 2 to Wild_Rabbit (family 206) in zone 103 within 15 min: family unsafe"),
            classic(when, "info", "bots: Bob pulled Goblin Weaver"),
            classic(when, "info", "bots: Bob pulled Goblin_Weaver"),
            classic(when, "info", "bots: Alice's party wiped at camp in zone 141 (2 of 4 dead in 3 min, avg 11, here 2): camp unsafe"),
            classic(when, "info", "bots: Alice's party wiped 4 times in zone 141 within 60 min: camp unsafe (wipe guard, carried by 2)"),
            classic(when, "info", "bots: Alice caught Carp"),
            classic(when, "info", "bots: Alice caught up with Realplayer; follow order done"),
            classic(when, "info", "bots: Alice gives up Wild Rabbit (no path)"),
            classic(when, "info", "bots: Alice (pool) starts mission sandoria 1"),
            classic(when, "info", "bots: Alice mission trip started (owns movement)"),
            classic(when, "info", "bots: Alice mission accepted sandoria 1"),
            classic(when, "info", "bots: Alice bag quest accepted gobbiebag"),
            classic(when, "info", "bots: Alice starts the Road to Aht Urhgan"),
            classic(when, "error", "bots: std::abort in xi::db::query"),
            classic(when, "warn", 'bots: party brain request failed: MODELTEXT99'),
            classic(when, "warn", "bots: Alice mission stopped: waiting for Realplayer"),
            classic(when, "info", "bots: Alice warped to Jeuno (unblock: blocked by Realplayer)"),
        ]
        out = self.run_digest("".join(rows), "2h", ["Alice", "Bob"])
        self.assertIn("module: bots: lsb-bots version 4", out)
        self.assertNotIn("=== Module:", out)
        self.assertNotIn("[say]", out)
        self.assertNotIn("Realplayer", out)
        self.assertNotIn("hey bots", out)
        self.assertIn("family 206 Wild Rabbit @ zone Valkurm Dunes", out)
        # One solo death plus the partied-death line's count of 2, on the same mob and zone.
        self.assertIn("pulls 1  deaths 3", out)
        self.assertIn("partied 2", out)
        self.assertNotIn("zone unknown", out)
        self.assertRegex(out, r"Goblin Weaver  pulls 2")
        self.assertRegex(out, r"(?m)^full wipes: 1$")
        self.assertRegex(out, r"(?m)^wipe guard: 1$")
        self.assertRegex(out, r"(?m)^caught: 1$")
        self.assertIn("Wild Rabbit", out)
        self.assertRegex(out, r"(?m)^starts: 4$")
        self.assertRegex(out, r"(?m)^trip resumes: 1$")
        self.assertIn("std::abort in xi::db::query", out)
        self.assertNotIn("MODELTEXT99", out)
        self.assertIn("waiting for [hidden]", out)
        self.assertIn("blocked by [hidden]", out)
        self.assertIn("Jeuno", out)
        self.assertIn(token_for("Alice"), out)
        self.assertNotIn("Bob", out)

    def test_until_and_bad_lines(self) -> None:
        now = datetime.now().replace(microsecond=0)
        text = "".join(
            [
                classic(now - timedelta(hours=3), "error", "bots: oldline broke"),
                classic(now - timedelta(minutes=90), "error", "bots: midline broke"),
                "[not-a-date][map][info] bots: brokenline\n",
                classic(now - timedelta(minutes=30), "error", "bots: newline broke"),
                "[25/12/26 12:00:00:000][map][info] bots: baddate broke (f:1)\n",
                "[99/99/99 99:99:99][map][info] bots: alsobad broke\n",
            ]
        )
        start = (now - timedelta(hours=2)).strftime("%Y-%m-%dT%H:%M:%S")
        end = (now - timedelta(hours=1)).strftime("%Y-%m-%dT%H:%M:%S")
        out = self.run_digest(text, start, until=end)
        self.assertIn("midline", out)
        self.assertNotIn("newline", out)
        self.assertNotIn("oldline", out)
        self.assertIn(f"until: {end}", out)
        self.assertRegex(out, r"(?m)^unparseable: [1-9]")
        utc = (datetime.now(timezone.utc) - timedelta(minutes=1)).strftime("%Y-%m-%dT%H:%M:%SZ")
        huge = "M" * 5000
        payload = {"ts": utc, "lvl": "error", "msg": "bots: longmarker " + huge}
        long_out = self.run_digest(json.dumps(payload) + "\n", "2h")
        self.assertIn("longmarker", long_out)
        self.assertNotIn(huge, long_out)
        self.assertRegex(long_out, r"(?m)^truncated: [1-9]")
        self.assertRegex(long_out, r"(?m)^bot lines: 1$")
        self.assertRegex(long_out, r"(?m)^lines in window: 1$")

    def test_review_fixes(self) -> None:
        mod = load_logpass()
        quoted = mod.redact_text("bots: keystone home 'Realplayer' is not a city name", {"alice"}, SALT)
        self.assertNotIn("Realplayer", quoted)
        self.assertIn("'[hidden]'", quoted)
        pearl = mod.scrub_secrets("bots: addLinkpearl('Waypoint'")
        self.assertNotIn("Waypoint", pearl)
        self.assertIn("addLinkpearl('#')", pearl)
        brain, chat = mod.redact_chat('bots: party brain on "what version is this secretphrase": hunt_yes')
        self.assertTrue(chat)
        self.assertNotIn("secretphrase", brain)
        self.assertNotIn("version", brain)
        wanted, chat = mod.redact_chat('bots: the party brain wanted camp broken on "stop the version": which doesn\'t say to')
        self.assertTrue(chat)
        self.assertNotIn("version", wanted)
        named, chat = mod.redact_chat("bots: the party brain named something unknown: what version is this")
        self.assertTrue(chat)
        self.assertNotIn("version", named)
        split, chat = mod.redact_chat('bots: party brain on "what version is this')
        self.assertTrue(chat)
        self.assertNotIn("version", split)
        self.assertEqual(mod.version_rank('bots: party brain on "what version is this'), 0)
        self.assertEqual(mod.version_rank("bots: lsb-bots version 4"), 2)
        low = mod.redact_text("bots: keystone home 'realplayer' is not a city name", {"alice"}, SALT)
        self.assertNotIn("realplayer", low)
        self.assertIn("'[hidden]'", low)

        now = datetime.now()
        when = now - timedelta(minutes=5)
        rows = [
            classic(when, "info", "=== Module: lsb-bots ==="),
            classic(when, "info", 'bots: party brain on "what version is this secretphrase": hunt_yes'),
            classic(when, "info", "bots: Alice holds its hunt: partied, camp in zone 141 (here 230)"),
            classic(when, "info", "bots: Alice pulled Crab"),
            classic(when, "warn", "bots: Bob not sent to zone 50 at the origin (no real spot)"),
            classic(when, "info", "bots: Bob pulled Bee"),
            classic(when, "info", "bots: Bob's party skips camp in zone 88 (unsafe after a wipe, 5 min left, avg 10)"),
            classic(when, "info", "bots: Bob pulled Hare"),
            classic(when, "warn", "bots: synth recipes did not load"),
            classic(when, "info", "bots: Alice synth NQ Sheet"),
            classic(when, "warn", "bots: keystone home 'Realplayer' is not a city name; using the default"),
            classic(when, "warn", "bots: keystone home 'realplayer' is not a city name; using the default"),
            classic(when, "info", 'bots: party brain on "what version is this'),
            classic(when, "info", "bots: Cara handoff expired (zone 240); back in the pool"),
            classic(when, "info", "bots: Cara pulled Ant"),
            classic(when, "info", "bots: Dee walks to zone line 12 toward zone 50"),
            classic(when, "info", "bots: Dee pulled Wasp"),
            classic(when, "info", "bots: Eve Valkurm -> zone 77 over the hop cap on foot (mission): its party walks take the instant move for 10 min"),
            classic(when, "info", "bots: Eve pulled Pugil"),
            classic(when, "info", "bots: Finn zone 103 -> zone 77 over the hop cap on foot (mission): its party walks take the instant move for 10 min"),
            classic(when, "info", "bots: Finn pulled Leech"),
            classic(when, "info", "bots: Gina's party: no other camp, holding (left 10,20 in zone 126 on the camp clock; out for 5 min)"),
            classic(when, "info", "bots: Gina pulled Bat"),
        ]
        out = self.run_digest("".join(rows), "2h", ["Alice", "Bob", "Cara", "Dee", "Eve", "Finn", "Gina"])
        self.assertIn("module: === Module: lsb-bots ===", out)
        self.assertNotIn("secretphrase", out)
        self.assertNotIn("what version", out)
        pulls = out.split("pulls:", 1)[1].split("quests:", 1)[0]
        self.assertIn("Crab @ zone Southern San d'Oria", pulls)
        self.assertNotIn("zone 141", pulls)
        self.assertIn("Bee  pulls 1", pulls)
        self.assertNotIn("zone unknown", pulls)
        self.assertNotIn("@ zone 50", pulls)
        self.assertIn("Hare  pulls 1", pulls)
        self.assertNotIn("zone 88", pulls)
        self.assertRegex(out, r"(?m)^synths: 1$")
        self.assertNotIn("Realplayer", out)
        self.assertNotIn("realplayer", out)
        self.assertNotIn("Waypoint", out)
        self.assertNotIn("what version", out)
        self.assertIn("Ant  pulls 1", pulls)
        self.assertNotIn("zone 240", pulls)
        self.assertIn("Wasp  pulls 1", pulls)
        self.assertNotIn("@ zone 50", pulls)
        self.assertIn("Pugil  pulls 1", pulls)
        self.assertNotIn("zone 77", pulls)
        self.assertIn("Leech @ zone Valkurm Dunes", pulls)
        self.assertIn("Bat  pulls 1", pulls)
        self.assertNotIn("zone 126", pulls)

        done = subprocess.run(
            [sys.executable, str(SCRIPT), "--log", str(self.dir / "map-server.log"), "--since", "999999999999h", "--salt-file", str(self.dir / "salt")],
            check=False,
            capture_output=True,
            text=True,
        )
        self.assertNotEqual(done.returncode, 0)
        self.assertNotIn("Traceback", done.stderr)
        self.assertIn("bad time", done.stderr)

    def test_salt_file_mode(self) -> None:
        log = self.dir / "map-server.log"
        when = datetime.now() - timedelta(minutes=1)
        log.write_text(classic(when, "info", "bots: tick 1.0 ms average, 2.0 ms worst over 10 ticks, 1 bots online"), encoding="utf-8")
        env = os.environ.copy()
        env["HOME"] = str(self.dir)
        done = subprocess.run(
            [sys.executable, str(SCRIPT), "--log", str(log), "--since", "2h"],
            check=False,
            capture_output=True,
            text=True,
            env=env,
        )
        self.assertEqual(done.returncode, 0, done.stderr)
        salt_path = self.dir / ".freetail-logpass-salt"
        self.assertTrue(salt_path.is_file())
        self.assertEqual(stat.S_IMODE(salt_path.stat().st_mode), 0o600)
        secret = salt_path.read_text(encoding="utf-8").strip()
        self.assertTrue(secret)
        self.assertNotIn(secret, done.stdout)
        self.assertNotIn(str(salt_path), done.stdout)

    def test_new_families(self) -> None:
        now = datetime.now()
        earlier = now - timedelta(minutes=70)
        when = now - timedelta(minutes=10)
        hour_early = earlier.strftime("%Y-%m-%d %H")
        hour_late = when.strftime("%Y-%m-%d %H")
        self.assertNotEqual(hour_early, hour_late)
        rows = [
            classic(earlier, "info", "bots: Alice walk fallback warp Valkurm Dunes -> Konschtat Highlands (stuck, 61s) pos 12.0,-3.0,40.0 flat 8.0 dy 1.0"),
            classic(when, "info", "bots: Alice walk fallback instant Jeuno -> Valkurm Dunes (rest of trip, 90s)"),
            classic(when, "info", "bots: Bob walk fallback instant West Ronfaure -> Valkurm Dunes (no progress, 60s) pos 1.0,2.0,3.0 flat 4.0 dy 0.5"),
            classic(earlier, "info", "bots: Alice's party disbands: no camp after 12 minutes forming"),
            classic(when, "info", "bots: Alice's party disbands: no camp after 12 minutes forming"),
            classic(when, "info", "bots: idle party: Alice (4 members, 3 at camp, camp 103, idle 11 min): at camp - no puller look (dead)"),
            classic(when, "info", "bots: Alice's party drops its camp in zone Valkurm Dunes: no pull look for 10 min (avoids it 30 min)"),
            classic(when, "info", "bots: Alice can't reach the camp point 120,-34 in Valkurm Dunes: no other camp point there"),
            classic(when, "info", "bots: Alice can't reach the camp point -10,20 in Konschtat Highlands: tries the next one at 5,6 (40 yalms away)"),
            classic(when, "info", "bots: Alice drops Realplayer from the party: can't reach Valkurm Dunes (no path; apart 8 min, in Jeuno)"),
            classic(when, "info", "bots: party Alice arrived at 103 (3/6 members, partyid 99)"),
            classic(when, "info", "bots: idle party: Alice (4 members, 2 in zone, camp none, idle 11 min): arrived, waiting for members (2 here)"),
            classic(when, "info", "bots: Bob is pulling for Alice's party"),
            classic(when, "info", "bots: Alice takes up farm (item 538) at Valkurm Dunes"),
            classic(when, "info", "bots: Alice engages Crab (lv 14, Tough) pick hp 90% mp 40 (kept: subjob errand)"),
            classic(when, "info", "bots: Alice drops its subjob trip: party camp (resumes once the party ends)"),
            classic(when, "info", "bots: Alice levels first: item 538 needs lv 30"),
            classic(when, "info", "bots: Alice asks Realplayer for help with item 538"),
            classic(when, "info", "bots: Alice help with item 538: Realplayer said yes"),
            classic(when, "info", "bots: Alice help with item 538: no reply"),
            classic(when, "info", "bots: Bob helps 3 bots farm Magicked Skull"),
            classic(when, "info", "bots: Bob gives up: nothing to kill for 30 min"),
            classic(when, "info", "bots: Alice got Magicked Skull with Bob"),
            classic(earlier, "info", "bots: Alice road cooldown in Valkurm Dunes (60 min)"),
            classic(when, "info", "bots: Alice road cooldown in Konschtat Highlands (60 min)"),
            classic(when, "info", "bots: Alice takes another road: Valkurm Dunes cooling"),
            classic(when, "info", "bots: Alice engages Crab (lv 18, Tough) pick hp 80% mp no pool (kept: lvl18)"),
            classic(when, "info", "bots: Alice helps Realplayer with Leaping Lizzy"),
            classic(when, "info", "bots: sage Bob helps Oconnor with Leaping Lizzy"),
            classic(when, "info", "bots: Alice now camps Leaping Lizzy for Realplayer"),
            classic(when, "info", "bots: Alice stops helping Realplayer (player left)"),
            classic(when, "info", "bots: helper Bob stops helping Realplayer (thanks)"),
            classic(when, "info", "bots: Alice tells Realplayer no one can help"),
            classic(when, "info", "bots: Alice hunt help held: zoning"),
            classic(when, "info", "bots: Alice subjob quest farm too hard solo: Crab (Tough, lv 20), row"),
            classic(when, "info", "bots: Alice subjob quest farm too hard solo: Crab (Tough, lv 21), no row"),
            classic(when, "info", "bots: Alice shard attaches (rescue: stalled on the step)"),
            classic(when, "info", "bots: shard verdict Alice errand:subjob quest:3 attach"),
            classic(when, "info", "bots: shard verdict Alice errand:subjob quest:3 not stuck"),
            classic(when, "info", "bots: shard verdict Alice errand:subjob quest:3 excluded:cohort"),
            classic(when, "info", "bots: shard step done Alice errand:subjob quest:3 via level_first"),
            classic(when, "info", "bots: shard walkthrough missing (sandoria)"),
            classic(when, "info", "bots: shard walkthrough loaded (bastok)"),
            classic(when, "info", "bots: Alice warps by survival guide to Jeuno for 1000 gil"),
            classic(when, "info", "bots: Alice skips survival guide in Valkurm Dunes"),
            classic(when, "info", "bots: Alice gives up survival guide in Konschtat Highlands (2 of 3 bots in 10 min)"),
            classic(when, "info", "bots: Alice warps by home point 2 to Jeuno for 500 gil (from Valkurm Dunes home point #1)"),
            classic(when, "info", "bots: Alice takes the Ronfaure teleporter"),
            classic(when, "info", "bots: Alice rents a chocobo at San d'Oria"),
            classic(when, "info", "bots: Alice waits for the selbina ferry toward Mhaura"),
            classic(when, "info", "bots: Alice walks to the selbina ferry toward Mhaura"),
            classic(when, "info", "bots: Alice walks to the delkfutt door toward Qufim"),
            classic(when, "info", "bots: Alice boards the selbina ferry toward Mhaura"),
            classic(when, "info", "bots: rides: 4 planned, 2 boarded (1 by deck); funnel: reached the departure zone 3, ticket in hand 2 (bought 1), waiting at the dock 2, boarded 2, landed 1; dropped before boarding 0, plans that kept their ride 0, trips open 1"),
            classic(when, "info", "bots: chat reply rejected (Alice, fewer than 3 letters)"),
            classic(when, "info", "bots: chat reply rejected (Alice, repeated character), 2 more since last"),
            classic(when, "info", "bots: pilot Alice: say refused (empty, 1 more since last)"),
            classic(when, "info", "bots: farprobe Valkurm line z1a fwd 88.8,77.7,66.6 rev none partial none flat none aim none gap none"),
            classic(earlier, "info", "bots: farprobe Jugner z2w2 West_Ronfaure->Jugner full end 88.8,77.7,66.6 points 4 len 12.5"),
        ]
        hidden = ("Realplayer", "Oconnor", "Alice", "Bob", "88.8", "77.7", "66.6", "partyid", "12.0,-3.0", "delkfutt")
        out = self.run_digest("".join(rows), "2h", ["Alice", "Bob"], extra=["--self-check"])
        for gone in hidden:
            self.assertNotIn(gone, out, gone)
        self.assertIn("## Walk fallbacks", out)
        self.assertRegex(out, r"(?m)^total: 3$")
        self.assertIn(hour_early, out)
        self.assertIn(hour_late, out)
        self.assertIn("warp Valkurm Dunes -> Konschtat Highlands (stuck)", out)
        self.assertIn("instant Jeuno -> Valkurm Dunes (rest of trip)", out)
        self.assertIn("instant West Ronfaure -> Valkurm Dunes (no progress)", out)
        self.assertIn("place suffix: 2", out)
        self.assertIn("## Party forming and camp", out)
        self.assertIn("disbands: no camp after 12 minutes forming", out)
        self.assertIn("camp dropped: no puller look (dead)", out)
        self.assertIn("camp dropped: no pull look in Valkurm Dunes", out)
        self.assertIn("can't reach camp point in Valkurm Dunes: no other point", out)
        self.assertIn("can't reach camp point in Konschtat Highlands: next point", out)
        self.assertIn("can't reach camp in Valkurm Dunes: member dropped", out)
        self.assertIn("arrived zone Valkurm Dunes: 3 of 6 present", out)
        self.assertIn("arrived, waiting for members (2 here)", out)
        self.assertIn("... and 1 more (1 lines)", out)
        self.assertIn("## Subjob errands", out)
        self.assertIn("kept: subjob errand", out)
        self.assertIn("dropped subjob trip: party camp", out)
        self.assertIn("... and 2 more (2 lines)", out)
        self.assertIn("asks a player for help with item 538", out)
        self.assertIn("help with item 538: said yes", out)
        self.assertIn("help with item 538: no reply", out)
        self.assertIn("helper farms Magicked Skull for 3 bots", out)
        self.assertIn("helper gives up: nothing to kill for 30 min", out)
        self.assertIn("helper got Magicked Skull", out)
        self.assertIn("## Road hunt", out)
        self.assertIn("road death: Valkurm Dunes", out)
        self.assertIn("road death: Konschtat Highlands", out)
        self.assertIn("zone cooled: Valkurm Dunes", out)
        self.assertIn("kept: lvl18", out)
        self.assertIn("## Hunt help", out)
        self.assertRegex(out, r"(?m)^   2  offer/start: Leaping Lizzy$")
        self.assertIn("start camp: Leaping Lizzy", out)
        self.assertIn("end: player left", out)
        self.assertIn("end: thanks", out)
        self.assertIn("offer: none free", out)
        self.assertIn("held: zoning", out)
        self.assertIn("## Rescue shard", out)
        self.assertRegex(out, r"(?m)^   1  row written$")
        self.assertRegex(out, r"(?m)^   1  no row$")
        self.assertRegex(out, r"(?m)^   1  attaches$")
        self.assertIn("verdict: attach", out)
        self.assertIn("verdict: not stuck", out)
        self.assertIn("verdict: excluded: cohort", out)
        self.assertIn("step done via level_first", out)
        self.assertIn("walkthrough loaded: bastok", out)
        self.assertIn("## Travel services", out)
        self.assertIn("survival guide warp to Jeuno", out)
        self.assertIn("survival guide miss in Valkurm Dunes", out)
        self.assertIn("survival guide miss in Konschtat Highlands", out)
        self.assertIn("home point warp to Jeuno", out)
        self.assertIn("outpost warp: Ronfaure", out)
        self.assertIn("chocobo at San d'Oria", out)
        self.assertRegex(out, r"(?m)^   2  planned selbina ferry toward Mhaura$")
        self.assertIn("boarded selbina ferry toward Mhaura", out)
        self.assertIn("census planned: 4", out)
        self.assertIn("census boarded: 2", out)
        self.assertIn("## Chat guard", out)
        self.assertIn("reply: fewer than 3 letters", out)
        self.assertIn("reply: repeated character", out)
        self.assertIn("pilot say: empty", out)
        self.assertIn("## Far-route probes", out)
        self.assertRegex(out, r"(?m)^total: 2$")
        self.assertRegex(out, r"(?m)^   2  farprobe\b")
        # Rows past the 8-line cap are still counted. The digest names the overflow.
        mod = load_logpass()
        checked = mod.read_report(
            self.dir / "map-server.log",
            now - timedelta(hours=3),
            now + timedelta(minutes=5),
            now,
            True,
            "2h",
            "",
            {"alice", "bob"},
            SALT,
        )
        self.assertIn("puller named", checked.party_form.rows)
        self.assertEqual(checked.party_form.total(), 10)
        self.assertIn("levels first: item 538 needs lv 30", checked.subjob.rows)
        self.assertIn("takes up farm (item 538) at Valkurm Dunes", checked.subjob.rows)
        self.assertEqual(checked.subjob.total(), 10)
        self.assertIn("walkthrough missing: sandoria", checked.shard.rows)
        # The place suffix and the census are not extra events.
        walk = out.split("## Walk fallbacks", 1)[1].split("## Party forming and camp", 1)[0]
        self.assertRegex(walk, r"(?m)^total: 3$")
        self.assertIn(f"   1  {hour_early}", walk)
        self.assertIn(f"   2  {hour_late}", walk)
        travel = out.split("## Travel services", 1)[1].split("## Chat guard", 1)[0]
        self.assertNotRegex(travel, r"(?m)^total: 1[0-9]")
        self.assertIn("by hour:", travel)

        quiet = self.run_digest(
            classic(when, "info", "bots: tick 1.0 ms average, 2.0 ms worst over 10 ticks, 1 bots online"),
            "2h",
            ["Alice"],
        )
        for heading in (
            "## Walk fallbacks",
            "## Party forming and camp",
            "## Subjob errands",
            "## Road hunt",
            "## Hunt help",
            "## Rescue shard",
            "## Travel services",
            "## Chat guard",
            "## Far-route probes",
        ):
            self.assertNotIn(heading, quiet)

    def test_new_family_secrets(self) -> None:
        when = datetime.now() - timedelta(minutes=5)
        line = (
            "bots: Alice walk fallback warp Valkurm Dunes -> Jeuno "
            "(stuck near 10.9.8.7 mail admin@zorvath.example path C:\\Users\\Zor Vath\\secret.lua for Realplayer, 40s) "
            "pos 1.0,2.0,3.0 flat 4.0 dy 1.0"
        )
        out = self.run_digest(classic(when, "info", line), "2h", ["Alice"])
        for gone in ("10.9.8.7", "admin@zorvath.example", "zorvath", "secret.lua", "Vath", "Realplayer", "C:\\Users", "pos 1.0"):
            self.assertNotIn(gone, out, gone)
        self.assertIn("warp Valkurm Dunes -> Jeuno (stuck near # mail # path # for [hidden])", out)
        self.assertRegex(out, r"(?m)^place suffix: 1$")

    def test_self_check(self) -> None:
        mod = load_logpass()
        self.assertEqual(mod.self_check_digest("Jeuno and Crab", {"crab"}), [])
        leaked = mod.self_check_digest("Jeuno met Realplayer", {"crab"})
        self.assertIn("Realplayer", leaked)
        when = datetime.now() - timedelta(minutes=5)
        clean = self.run_digest(
            classic(when, "info", "bots: Alice pulled Crab"),
            "2h",
            ["Alice"],
            extra=["--self-check"],
        )
        self.assertIn("Crab", clean)
        self.assertNotIn("Alice", clean)
        # A digest that still contains a capitalised word the scrubber did not see as a slot.
        dirty = self.dir / "dirty.txt"
        dirty.write_text("freetail logpass\nRealplayer walked to Jeuno\n", encoding="utf-8")
        bad = mod.self_check_digest(dirty.read_text(encoding="utf-8"), set())
        self.assertIn("Realplayer", bad)

    def test_seek_matches_full_and_reads_less(self) -> None:
        mod = load_logpass()
        now = datetime.now().replace(microsecond=0)
        log = self.dir / "big.log"
        start = now - timedelta(hours=2)
        span = timedelta(hours=48)
        count = 30000
        with log.open("w", encoding="utf-8") as handle:
            for i in range(count):
                at = now - span + (span * i // (count - 1))
                if i == 0:
                    handle.write(classic(at, "info", "bots: Zebra pulled Ancientmob"))
                    continue
                if i == count - 1:
                    handle.write(classic(at, "info", "bots: Zebra pulled Recentmob"))
                    continue
                if at >= start:
                    msg = "bots: tick 1.0 ms average, 2.0 ms worst over 10 ticks, 1 bots online"
                else:
                    msg = "bots: tick 9.0 ms average, 9.0 ms worst over 10 ticks, 1 bots online"
                # Pad so the file is multi-megabyte and the seek has something to skip.
                handle.write(classic(at, "info", msg + ("." * 80)))
        size = log.stat().st_size
        self.assertGreater(size, 2_000_000)
        sought = mod.read_report(log, start, now, now, True, "2h", "", None, SALT)
        seek_bytes = mod.last_bytes_read
        full = mod.read_report(log, start, now, now, True, "2h", "", None, SALT, force_full=True)
        self.assertEqual(mod.render(sought), mod.render(full))
        sought_text = mod.render(sought)
        self.assertIn("Recentmob", sought_text)
        self.assertNotIn("Ancientmob", sought_text)
        self.assertLess(seek_bytes, size // 5)

        messy = self.dir / "messy.log"
        with messy.open("w", encoding="utf-8") as handle:
            for i in range(40):
                at = now - timedelta(minutes=i)
                handle.write(classic(at, "info", f"bots: messycase pulled Crab"))
        window = now - timedelta(hours=2)
        skipped = mod.read_report(messy, window, now, now, True, "2h", "", None, SALT)
        whole = mod.read_report(messy, window, now, now, True, "2h", "", None, SALT, force_full=True)
        self.assertEqual(mod.render(skipped), mod.render(whole))
        self.assertEqual(skipped.pulls, 40)

    def test_list_budget_keeps_later_sections(self) -> None:
        now = datetime.now()
        when = now - timedelta(minutes=10)
        earlier = now - timedelta(minutes=70)
        words = (
            "alpha bravo charlie delta echo foxtrot golf hotel india juliet kilo lima"
        ).split()
        rows = []
        for word in words:
            rows.append(classic(when, "info", f"bots: Alice mission stopped: halted for {word}"))
        rows.append(classic(earlier, "info", "bots: Alice walk fallback warp Valkurm Dunes -> Jeuno (stuck, 61s)"))
        rows.append(classic(when, "info", "bots: Alice walk fallback warp Valkurm Dunes -> Jeuno (stuck, 62s)"))
        rows.append(classic(when, "info", "bots: Alice helps Bob with Leaping Lizzy"))
        rows.append(
            classic(
                when,
                "info",
                "bots: farprobe Valkurm line z1a fwd 1,2,3 rev none partial none flat none aim none gap none",
            )
        )
        out = self.run_digest("".join(rows), "2h", ["Alice", "Bob"], extra=["--self-check"])
        self.assertIn("## Hunt help", out)
        self.assertIn("## Far-route probes", out)
        self.assertNotIn("... truncated", out)
        self.assertLessEqual(out.count("\n"), 600)
        self.assertRegex(out, r"\.\.\. and 4 more \(4 lines\)")
        self.assertRegex(out, r"\d+h \d+, \d+h \d+")

    def test_real_levels_and_other_modules(self) -> None:
        when = datetime.now() - timedelta(minutes=5)
        utc = (datetime.now(timezone.utc) - timedelta(minutes=5)).strftime("%Y-%m-%dT%H:%M:%S.000Z")
        rows = [
            classic(when, "warn", "bots: fishing rods did not load"),
            classic(when, "error", "bots: std::abort in xi::db::query"),
            classic(when, "critical", "bots: map loop died"),
            classic(when, "warn", "luautils: database slow query"),
            classic(when, "error", "sql: Realplayer query failed badly"),
            classic(when, "info", "bots: Alice pulled Crab"),
            json.dumps({"ts": utc, "lvl": "warn", "msg": "navmesh: load failed"}) + "\n",
            json.dumps({"ts": utc, "lvl": "warning", "msg": "bots: legacy warning tag fired"}) + "\n",
        ]
        out = self.run_digest("".join(rows), "2h", ["Alice"])
        self.assertRegex(out, r"(?m)^   4  warn$")
        self.assertRegex(out, r"(?m)^   2  error$")
        self.assertRegex(out, r"(?m)^   1  critical$")
        self.assertIn("bots:", out)
        self.assertIn("fishing rods did not load", out)
        self.assertIn("legacy warning tag fired", out)
        self.assertIn("other modules:", out)
        self.assertIn("luautils", out)
        self.assertIn("navmesh", out)
        self.assertIn("sql", out)
        self.assertNotIn("Realplayer", out)
        self.assertNotIn("query failed badly", out)
        self.assertNotIn("database slow", out)

    def test_wipes_visible_and_row_sums(self) -> None:
        when = datetime.now() - timedelta(minutes=5)
        rows = []
        for i in range(10):
            rows.append(
                classic(
                    when,
                    "info",
                    f"bots: Leader's party lost 4 to Mobname{i} (family {i}) in zone {100 + i} within 15 min: family unsafe",
                )
            )
        rows.append(
            classic(
                when,
                "info",
                "bots: Leader's party wiped at camp in zone 141 (2 of 4 dead in 3 min, avg 11, here 2): camp unsafe",
            )
        )
        rows.append(
            classic(
                when,
                "info",
                "bots: Leader's party wiped in zone 141 over 15 min (3 of 4 dead, avg 11, here 2): camp unsafe",
            )
        )
        out = self.run_digest("".join(rows), "2h")
        self.assertRegex(out, r"(?m)^full wipes: 2$")
        self.assertRegex(out, r"(?m)^partied deaths: 40$")
        self.assertIn("wipes by zone:", out)
        self.assertRegex(out, r"(?m)^   2  zone Fort Ghelsba$")
        self.assertNotRegex(out, r"(?m)^\s+\d+\s+@ zone")
        self.assertRegex(out, r"deaths 4  wipes 0  partied 4")
        for line in out.splitlines():
            found = re.match(
                r"\s*(\d+)\s+.*pulls (\d+)  deaths (\d+)  wipes (\d+)  partied (\d+)",
                line,
            )
            if found is None:
                continue
            first, pulls, deaths, wipes, partied = (int(part) for part in found.groups())
            self.assertEqual(first, pulls + deaths + wipes, line)
            self.assertGreaterEqual(deaths, partied, line)

    def test_zone_from_last_stand_or_omitted(self) -> None:
        when = datetime.now() - timedelta(minutes=5)
        rows = [
            classic(when, "info", "bots: Alice takes up farm (prey) at Valkurm Dunes"),
            classic(when, "info", "bots: Alice dies to Bull Dhalmel lv 7 after 3 s, engaged at hp 1% mp 0%, casts 0"),
            classic(when, "info", "bots: Alice pulled Mighty Rarab"),
            classic(when, "info", "bots: Bob dies to Amber Quadav lv 8 after 3 s, engaged at hp 1% mp 0%, casts 0"),
        ]
        out = self.run_digest("".join(rows), "2h", ["Alice", "Bob"], extra=["--self-check"])
        self.assertIn("Bull Dhalmel @ zone Valkurm Dunes", out)
        self.assertIn("Mighty Rarab @ zone Valkurm Dunes", out)
        self.assertIn("Amber Quadav  pulls 0  deaths 1", out)
        self.assertNotIn("zone unknown", out)
        self.assertNotIn("Amber Quadav @", out)

    def test_item_slot_is_not_hidden(self) -> None:
        when = datetime.now() - timedelta(minutes=5)
        rows = [
            classic(when, "info", "bots: Alice granted Meat Mithkabob x4 (unblock: food)"),
            classic(
                when,
                "info",
                "bots: Alice granted Bronze Ingot x2 (unblock: needs it for Iron Sheet, no source)",
            ),
        ]
        out = self.run_digest("".join(rows), "2h", ["Alice"], extra=["--self-check"])
        self.assertIn("Meat Mithkabob", out)
        self.assertIn("Bronze Ingot", out)
        self.assertIn("needs it for Iron Sheet, no source", out)
        self.assertNotIn("granted [hidden]", out)
        self.assertNotIn("needs it for [hidden]", out)

    def test_unparseable_prefixes(self) -> None:
        when = datetime.now() - timedelta(minutes=5)
        rows = [classic(when, "info", "bots: Alice pulled Crab")]
        rows += ["[broken][map][info] bots: Realplayer shapeone stayed\n"] * 3
        rows += ["{not-json Realplayer shapetwo stayed\n"] * 2
        rows += ["[also][bad] Realplayer shapethree stayed\n"]
        out = self.run_digest("".join(rows), "2h", ["Alice"])
        self.assertRegex(out, r"(?m)^unparseable: 6$")
        self.assertNotIn("Realplayer", out)
        self.assertIn("shapeone", out)
        self.assertIn("shapetwo", out)
        self.assertIn("shapethree", out)
        shown = [line for line in out.splitlines() if "shape" in line]
        self.assertLessEqual(len(shown), 3)
        for line in shown:
            prefix = line.split("  ", 1)[1]
            self.assertLessEqual(len(prefix), 60)

    def test_diary_deaths_levels_wipes_and_zone_names(self) -> None:
        # Format strings: bot_ai.cpp "died in {}", "dies to {}", "wiped at camp",
        # "wiped in zone {} over", "does not head back", bot_pool.cpp diary wrapper,
        # bot_gear.cpp "reached level {}", bot_pull.cpp wipe guard.
        now = datetime.now()
        early = now - timedelta(minutes=70)
        when = now - timedelta(minutes=10)
        rows = [
            classic(early, "info", "luautils: map tick ordinary"),
            classic(early, "info", "bots: Alice is in zone 103"),
            classic(early, "info", "bots: Alice pulled Crab"),
            classic(
                early,
                "info",
                "bots: Alice dies to Crab lv 12 after 3 s, engaged at hp 10% mp 0%, casts 0",
            ),
            classic(early, "info", "bots: Alice diary: died in Valkurm Dunes"),
            classic(early, "info", "bots: Bob diary: died in Gusgen Mines"),
            classic(when, "info", "bots: Cara diary: died in zone 99999"),
            classic(
                when,
                "info",
                "bots: Alice's party lost 2 to Crab (family 9) in zone 103 within 15 min: family unsafe here for this party 30 min",
            ),
            classic(
                when,
                "info",
                "bots: Alice's party wiped at camp in zone 141 (2 of 4 dead in 3 min, avg 11, here 2): camp unsafe for this party at level 11 and below for 30 min",
            ),
            classic(
                when,
                "info",
                "bots: Alice's party wiped in zone 196 over 15 min (3 of 4 dead, avg 11, here 2): camp unsafe for this party at level 11 and below for 30 min",
            ),
            classic(when, "info", "bots: Alice diary: wiped at Fort Ghelsba, heading back"),
            classic(when, "info", "bots: Bob diary: wiped at Gusgen Mines, heading back"),
            classic(when, "info", "bots: Cara diary: wiped at Valkurm Dunes, heading back"),
            classic(when, "info", "bots: Dee does not head back to Valkurm Dunes: unsafe after a wipe (12 min left)"),
            classic(
                when,
                "info",
                "bots: Alice's party wiped 4 times in zone 141 within 60 min: camp unsafe (wipe guard, carried by 2)",
            ),
            classic(early, "info", "bots: Alice diary: reached level 7"),
            classic(early, "info", "bots: Bob diary: reached level 12"),
            classic(when, "info", "bots: Cara diary: reached level 25"),
            classic(when, "info", "bots: Alice diary: gained 2 levels while away, now mnk 14"),
            classic(when, "info", "bots: Alice mission stopped: waiting for Realplayer"),
            classic(when, "warn", "sql: nothing bots about this"),
        ]
        bots = sum(1 for row in rows if "bots:" in row)
        out = self.run_digest("".join(rows), "2h", ["Alice", "Bob", "Cara", "Dee"], extra=["--self-check"])
        self.assertRegex(out, rf"(?m)^lines in window: {len(rows)}$")
        self.assertRegex(out, rf"(?m)^bot lines: {bots}$")
        # Diary deaths, not the one "dies to".
        self.assertRegex(out, r"(?m)^deaths: 3$")
        self.assertIn("by killer:", out)
        self.assertRegex(out, r"(?m)^   1  Crab$")
        self.assertIn("deaths by zone:", out)
        self.assertRegex(out, r"(?m)^   1  zone Valkurm Dunes$")
        self.assertRegex(out, r"(?m)^   1  zone Gusgen Mines$")
        self.assertRegex(out, r"(?m)^   1  zone 99999$")
        # The partied line names the mob and the zone. The dies-to shares that stand zone.
        self.assertIn("family 9 Crab @ zone Valkurm Dunes", out)
        self.assertIn("pulls 1  deaths 3", out)
        self.assertNotRegex(out, r"(?m)^\s+\d+\s+@ zone")
        # Camp + spread are the wipe total. Three heading-back lines and one refusal are follow-ups.
        self.assertRegex(out, r"(?m)^full wipes: 2$")
        self.assertRegex(out, r"(?m)^wipe guard: 1$")
        self.assertRegex(out, r"(?m)^   1  zone Fort Ghelsba$")
        self.assertRegex(out, r"(?m)^   1  zone Gusgen Mines$")
        self.assertIn("wipe follow-ups:", out)
        heading = [line for line in out.splitlines() if "heading back:" in line]
        self.assertEqual(len(heading), 3, heading)
        self.assertIn("heading back: zone Fort Ghelsba", out)
        self.assertIn("heading back: zone Gusgen Mines", out)
        self.assertIn("heading back: zone Valkurm Dunes", out)
        self.assertIn("does not head back: zone Valkurm Dunes", out)
        self.assertIn("## Level-ups", out)
        self.assertRegex(out, r"(?m)^total: 3$")
        self.assertIn("by band:", out)
        self.assertRegex(out, r"(?m)^   1  1-10$")
        self.assertRegex(out, r"(?m)^   1  11-20$")
        self.assertRegex(out, r"(?m)^   1  21-30$")
        self.assertNotIn("while away", out)
        self.assertNotIn("Realplayer", out)
        self.assertNotIn("Alice", out)
        self.assertNotIn("Bob", out)
        hour_early = early.strftime("%Y-%m-%d %H")
        hour_late = when.strftime("%Y-%m-%d %H")
        self.assertIn(hour_early, out)
        self.assertIn(hour_late, out)

    def test_zone_table_flag(self) -> None:
        mod = load_logpass()
        self.assertEqual(mod.ZONE_NAMES[103], "Valkurm Dunes")
        self.assertEqual(mod.ZONE_NAMES[141], "Fort Ghelsba")
        self.assertEqual(mod.ZONE_NAMES[196], "Gusgen Mines")
        self.assertEqual(mod.ZONE_NAMES[230], "Southern San d'Oria")
        self.assertEqual(mod.zone_phrase("103"), "zone Valkurm Dunes")
        self.assertEqual(mod.zone_phrase("99999"), "zone 99999")
        self.assertEqual(mod.pretty_zone("Southern_San_dOria"), "Southern San d'Oria")
        self.assertEqual(mod.pretty_zone("Chateau_dOraguille"), "Chateau d'Oraguille")
        shown = subprocess.run(
            [sys.executable, str(SCRIPT), "--print-zone-table"],
            check=False,
            capture_output=True,
            text=True,
        )
        self.assertEqual(shown.returncode, 0, shown.stderr)
        self.assertIn("103: 'Valkurm Dunes'", shown.stdout)
        sql = self.dir / "zone_settings.sql"
        sql.write_text(
            "INSERT INTO `zone_settings` VALUES (103,'127.0.0.1',54230,'Valkurm_Dunes');\n"
            "INSERT INTO `zone_settings` VALUES (233,'127.0.0.1',54230,'Chateau_dOraguille');\n",
            encoding="utf-8",
        )
        done = subprocess.run(
            [sys.executable, str(SCRIPT), "--print-zone-table", str(sql)],
            check=False,
            capture_output=True,
            text=True,
        )
        self.assertEqual(done.returncode, 0, done.stderr)
        self.assertIn("103: 'Valkurm Dunes'", done.stdout)
        self.assertIn("233: \"Chateau d'Oraguille\"", done.stdout)
        self.assertNotIn("127.0.0.1", done.stdout)


if __name__ == "__main__":
    unittest.main()
