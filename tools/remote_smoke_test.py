#!/usr/bin/env python3
"""Checks a running SoftProjector web remote. Usage: remote_smoke_test.py http://127.0.0.1:8765 PIN
Expects the test song created by the CI script (number 7, two verses). Standard library only."""
import json, sys, urllib.request, urllib.error

base, pin = sys.argv[1].rstrip("/"), sys.argv[2]
failed = 0

def call(path, body=None, pin_header=pin):
    req = urllib.request.Request(base + path, data=None if body is None else json.dumps(body).encode(),
                                 headers={"X-Pin": pin_header, "Content-Type": "application/json"})
    try:
        with urllib.request.urlopen(req, timeout=8) as r:
            raw = r.read()
            return r.status, (json.loads(raw) if raw[:1] in (b"{", b"[") else raw.decode("utf-8", "replace"))
    except urllib.error.HTTPError as e:
        raw = e.read()
        try: return e.code, json.loads(raw)
        except Exception: return e.code, raw.decode("utf-8", "replace")

def check(name, cond, extra=""):
    global failed
    print(("PASS  " if cond else "FAIL  ") + name + ("" if cond else "   -> " + str(extra)[:300]))
    if not cond: failed += 1

code, page = call("/")
check("page is served", code == 200 and "SoftProjector" in page, (code, str(page)[:80]))
code, _ = call("/api/state?rev=0", pin_header="")
check("no PIN -> 401", code == 401, code)
code, _ = call("/api/state?rev=0", pin_header="000000")
check("wrong PIN -> 401", code == 401, code)
code, st = call("/api/state?rev=0")
check("state with PIN", code == 200 and st.get("ok") and st["live"]["type"] == "none" and st["locked"] is False, st)
rev = st.get("rev", 0)
code, same = call("/api/state?rev=%d" % rev)
check("unchanged state answers 'same'", code == 200 and same.get("same") is True, same)

code, r = call("/api/songs?q=7")
check("search by number", code == 200 and any(x["number"] == 7 for x in r.get("results", [])), r)

code, r = call("/api/announcements")
check("announcements list", code == 200 and isinstance(r.get("announcements"), list), r)
code, r = call("/api/song_preview", {"title": "", "text": "Name\n\nline one\nline two\n\nChorus:\nla la\n\nline three\n\nChorus:\nla la"})
check("pasted song is split", code == 200 and len(r.get("verses", [])) == 3 and r.get("title") == "Name", r)
code, r = call("/api/songbooks")
books = r.get("books", []) if isinstance(r, dict) else []
check("songbooks list", code == 200 and any(b.get("count", 0) >= 1 for b in books), r)
if books:
    code, r = call("/api/songs?book=%d" % books[0]["id"])
    check("songs of a songbook", code == 200 and len(r.get("results", [])) == books[0]["count"], r)
code, r = call("/api/songs?q=" + urllib.request.quote("тестовая"))
check("search by title (case-insensitive, Cyrillic)", code == 200 and len(r.get("results", [])) >= 1, r)
code, r = call("/api/songs?q=" + urllib.request.quote("слова припева"))
check("search in lyrics", code == 200 and len(r.get("results", [])) >= 1, r)
sid = (r.get("results") or [{"id": 1}])[0]["id"]

code, song = call("/api/song?id=%d" % sid)
check("song has 2 verses with labels", code == 200 and len(song.get("verses", [])) == 2 and song["verses"][1]["label"] == "Припев", song)
code, _ = call("/api/song?id=99999")
check("unknown song -> 404", code == 404, code)

code, r = call("/api/cmd", {"cmd": "song", "source": "db", "id": sid, "verse": 0})
live = (r.get("state") or {}).get("live", {}) if isinstance(r, dict) else {}
check("show song verse 1", code == 200 and live.get("type") == "song" and live.get("songId") == sid and live.get("current") == 0, r)
code, r = call("/api/cmd", {"cmd": "next"})
live = (r.get("state") or {}).get("live", {}) if isinstance(r, dict) else {}
check("next -> verse 2", code == 200 and live.get("current") == 1, r)
code, r = call("/api/cmd", {"cmd": "prev"})
live = (r.get("state") or {}).get("live", {}) if isinstance(r, dict) else {}
check("prev -> verse 1", code == 200 and live.get("current") == 0, r)
code, r = call("/api/cmd", {"cmd": "clear"})
live = (r.get("state") or {}).get("live", {}) if isinstance(r, dict) else {}
check("clear -> not visible", code == 200 and live.get("visible") is False, r)
code, r = call("/api/cmd", {"cmd": "show"})
live = (r.get("state") or {}).get("live", {}) if isinstance(r, dict) else {}
check("show -> visible again", code == 200 and live.get("visible") is True, r)

code, r = call("/api/cmd", {"cmd": "plan_add", "id": sid})
plan = (r.get("state") or {}).get("plan", []) if isinstance(r, dict) else []
check("add song to plan", code == 200 and len(plan) == 1 and plan[0]["type"] == "song", r)
code, song = call("/api/song?plan=0")
check("read plan song", code == 200 and song.get("id") == sid, song)
code, r = call("/api/cmd", {"cmd": "song", "source": "plan", "index": 0, "verse": 1})
live = (r.get("state") or {}).get("live", {}) if isinstance(r, dict) else {}
check("show plan song verse 2", code == 200 and live.get("current") == 1, r)
# The test database has no Bible, so only the shape of the answers is checked here.
code, r = call("/api/bible/books")
check("bible: book list answers", code == 200 and r.get("ok") is True and isinstance(r.get("books"), list), r)
code, r = call("/api/bible/search?q=" + urllib.request.quote("иоанна 3 16"))
check("bible: search answers", code == 200 and r.get("ok") is True and isinstance(r.get("results"), list), r)
code, _ = call("/api/bible/chapter?book=x&chapter=1")
check("bible: unknown chapter -> 404", code == 404, code)
code, _ = call("/api/cmd", {"cmd": "bible", "book": "x", "chapter": 1, "from": 1, "to": 1})
check("bible: show unknown verse -> 404", code == 404, code)
code, r = call("/api/slides")
check("slides: list answers", code == 200 and r.get("ok") is True and isinstance(r.get("slideshows"), list), r)
code, _ = call("/api/slides/thumb?id=99999&n=0")
check("slides: unknown thumbnail -> 404", code == 404, code)
code, _ = call("/api/cmd", {"cmd": "slides", "id": 99999, "index": 0})
check("slides: unknown slide show -> 404", code == 404, code)
code, _ = call("/api/cmd", {"cmd": "goto", "index": 9999})
check("goto: out of range -> 404", code == 404, code)
code, _ = call("/api/cmd", {"cmd": "nonsense"})
check("unknown command -> 400", code == 400, code)

# A photo sent from a phone becomes a slide show and is shown.
import struct, zlib
def make_png(w=4, h=3):
    raw = b"".join(b"\x00" + b"\xc8\x28\x28" * w for _ in range(h))
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d) & 0xffffffff)
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b"")
png = make_png()
def upload(path, data, pin_header=pin):
    req = urllib.request.Request(base + path, data=data, headers={"X-Pin": pin_header, "Content-Type": "application/octet-stream"})
    try:
        with urllib.request.urlopen(req, timeout=20) as r:
            return r.status, json.loads(r.read())
    except urllib.error.HTTPError as e:
        return e.code, e.read()
code, _ = upload("/api/upload?batch=smoke1&name=x.png", png, pin_header="000000")
check("upload: wrong PIN -> 401", code == 401, code)
code, r = upload("/api/upload?batch=smoke1&name=photo.png", png)
check("upload: photo accepted", code == 200 and r.get("ok") is True, r)
code, r = call("/api/upload_done", {"batch": "smoke1", "title": "Smoke photos", "show": True})
check("upload: slide show made and shown", code == 200 and r.get("count") == 1, r)
code, r = call("/api/state?rev=0")
check("upload: picture on the screen", code == 200 and r.get("live", {}).get("type") == "picture", r)
code, r = call("/api/cmd", {"cmd": "announce_text", "title": "", "text": "Smoke announcement\n---\nSecond", "save": False})
live = (r.get("state") or {}).get("live", {}) if isinstance(r, dict) else {}
check("typed announcement shown, 2 slides", code == 200 and live.get("type") == "announce" and live.get("count") == 2, r)

# build 32: songs saved as blocks, song corrected from the tablet, slide show deleted, voice hints
code, r = call("/api/song_save", {"id": 0, "title": "Smoke edit", "blocks": [
    {"kind": "verse", "text": "line A\n3 куплет:\nline B https://example.org/1"}, {"kind": "chorus", "text": "la la"}]})
check("song_save: new song", code == 200 and r.get("id", 0) > 0, r)
nid = r.get("id", 0) if isinstance(r, dict) else 0
code, song = call("/api/song?id=%d" % nid)
blocks = song.get("blocks", []) if isinstance(song, dict) else []
check("song_save: part names and links removed", code == 200 and len(blocks) == 2 and blocks[0]["text"] == "line A\nline B", song)
code, r = call("/api/song_save", {"id": nid, "title": "Smoke edit 2", "blocks": [{"kind": "verse", "text": "only verse"}]})
code2, song = call("/api/song?id=%d" % nid)
check("song_save: song corrected", code == 200 and song.get("title") == "Smoke edit 2" and len(song.get("blocks", [])) == 1, song)
code, r = call("/api/slides")
shows = r.get("slideshows", []) if isinstance(r, dict) else []
if shows:
    code, r = call("/api/cmd", {"cmd": "slides_delete", "id": shows[-1]["id"]})
    code2, r2 = call("/api/slides")
    check("slides_delete", code == 200 and len(r2.get("slideshows", [])) == len(shows) - 1, r2)
code, r = call("/api/voice")
check("voice hints answer", code == 200 and isinstance(r.get("hints"), list), r)

print("\nRESULT:", "ALL PASSED" if not failed else "%d FAILED" % failed)
sys.exit(1 if failed else 0)
