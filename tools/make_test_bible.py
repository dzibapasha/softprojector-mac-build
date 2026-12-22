#!/usr/bin/env python3
"""Adds a Russian Synodal Bible to a SoftProjector database (for the voice test on the build server).
Usage: make_test_bible.py spData.sqlite ru_synod.json
The JSON is the public one from github.com/thiagobodruk/bible (books with "abbrev" and "chapters")."""
import json, sqlite3, sys

NAMES = ("Бытие|Исход|Левит|Числа|Второзаконие|Иисус Навин|Книга Судей|Руфь|1-я Царств|2-я Царств|3-я Царств|"
         "4-я Царств|1-я Паралипоменон|2-я Паралипоменон|Ездра|Неемия|Есфирь|Иов|Псалтирь|Притчи|Екклесиаст|"
         "Песня Песней|Исаия|Иеремия|Плач Иеремии|Иезекииль|Даниил|Осия|Иоиль|Амос|Авдий|Иона|Михей|Наум|Аввакум|"
         "Софония|Аггей|Захария|Малахия|От Матфея|От Марка|От Луки|От Иоанна|Деяния|Иакова|1-е Петра|2-е Петра|"
         "1-е Иоанна|2-е Иоанна|3-е Иоанна|Иуды|Римлянам|1-е Коринфянам|2-е Коринфянам|Галатам|Ефесянам|"
         "Филиппийцам|Колоссянам|1-е Фессалоникийцам|2-е Фессалоникийцам|1-е Тимофею|2-е Тимофею|Титу|Филимону|"
         "Евреям|Откровение").split("|")
ORDER = ("gn ex lv nm dt js jz rt 1sm 2sm 1rs 2rs 1cr 2cr ed ne et jó sl pv ec ct is jr lm ez dn os jl am ob jn mq "
         "na hc sf ag zc ml mt mc lc jo atos tg 1pe 2pe 1jo 2jo 3jo jd rm 1co 2co gl ef fp cl 1ts 2ts 1tm 2tm tt fm hb ap").split()

db = sqlite3.connect(sys.argv[1])
books = json.load(open(sys.argv[2], encoding="utf-8-sig"))
db.execute("INSERT INTO BibleVersions (id, bible_name, abbreviation, information, right_to_left) VALUES (1, 'Синодальный перевод', 'RST', '', 0)")
rows = []
chapters = {}
for b in books:
    bk = ORDER.index(b["abbrev"]) + 1
    chapters[bk] = len(b["chapters"])
    for c, ch in enumerate(b["chapters"]):
        for v, t in enumerate(ch):
            rows.append((f"{bk}_{c+1}_{v+1}", 1, bk, c + 1, v + 1, t))
db.executemany("INSERT INTO BibleVerse (verse_id, bible_id, book, chapter, verse, verse_text) VALUES (?,?,?,?,?,?)", rows)
db.executemany("INSERT INTO BibleBooks (bible_id, id, book_name, chapter_count) VALUES (1,?,?,?)",
               [(i + 1, n, chapters.get(i + 1, 0)) for i, n in enumerate(NAMES)])
db.execute("DELETE FROM Settings WHERE type = 'bible1'")
db.execute("INSERT INTO Settings (type, sets) VALUES ('bible1', 'primary = 1\nsecondary = none\ntrinary = none\noperator = same')")
db.commit()
print("verses:", len(rows))
