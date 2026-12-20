#!/usr/bin/env python3
"""Build a piper voice lexicon (entry → phoneme symbols) for oa::tts G2P.

The lexicon is a bundle asset (never committed to the repo): each line is
"<entry>\\t<sym1> <sym2> ..." where the symbols are keys of the voice
config's phoneme_id_map (pinyin initials/finals + tone digits + punctuation
for the zh voices). Entry-level hits win over single characters at runtime
(longest-match tokenization), which is the D1-approved multi-pronunciation
disambiguation: word entries generated with pypinyin's phrase dictionary
override character defaults ("银行" → y in2 h ang2 while "行" alone → x ing2).

Usage:
    python3 scripts/build_piper_lexicon.py \
        --voice-json /data/models/piper-zh_CN-chaowen-medium/voice.json \
        --phrases scripts/tts_piper_zh_phrases.txt \
        --output /data/models/piper-zh_CN-chaowen-medium/lexicon.txt

Sources: character readings from pypinyin (MIT, offline tool chain only —
nothing here links into the library); phrase list from the repo-local
phrases file (repo-authored, MIT). Every symbol emitted is validated
against the voice's phoneme_id_map; misses are reported, not silently
dropped.
"""

import argparse
import sys

from pypinyin import lazy_pinyin, Style

INITIALS = [
    "zh", "ch", "sh",
    "b", "p", "m", "f", "d", "t", "n", "l", "g", "k", "h", "j", "q", "x",
    "r", "z", "c", "s", "y", "w",
]


def pinyin_to_symbols(pinyin: str, allowed: set[str]) -> list[str] | None:
    """Split one TONE3 syllable (e.g. "zhong1") into voice symbols."""
    tones = "12345"
    tone = ""
    while pinyin and pinyin[-1] in tones:
        tone = pinyin[-1] + tone
        pinyin = pinyin[:-1]
    if not pinyin:
        return None
    initial = ""
    for cand in INITIALS:
        if pinyin.startswith(cand):
            initial = cand
            break
    final = pinyin[len(initial):]
    symbols = []
    if initial:
        symbols.append(initial)
    if final:
        symbols.append(final)
    if tone:
        symbols.append(tone)
    if all(s in allowed for s in symbols):
        return symbols
    return None


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--voice-json", required=True)
    parser.add_argument("--phrases")
    parser.add_argument("--output", required=True)
    args = parser.parse_args()

    import json

    with open(args.voice_json, encoding="utf-8") as f:
        config = json.load(f)
    allowed = set(config.get("phoneme_id_map", {}))
    if not allowed:
        print("voice config has no phoneme_id_map", file=sys.stderr)
        return 2

    lines: list[str] = []
    skipped: list[str] = []
    entries: set[str] = set()

    # Punctuation carried by the voice's own symbol table maps to itself.
    # Whitespace symbols are skipped: the runtime tokenizer drops whitespace
    # before matching, so a lexicon entry for it is unreachable.
    for symbol in sorted(allowed):
        if len(symbol) == 1 and not symbol.isalnum() and not symbol.isspace():
            lines.append(f"{symbol}\t{symbol}")
            entries.add(symbol)

    # Phrase entries first (they win longest-match over single characters).
    phrase_count = 0
    if args.phrases:
        with open(args.phrases, encoding="utf-8") as f:
            for raw in f:
                word = raw.strip()
                if not word or word.startswith("#"):
                    continue
                syllables = lazy_pinyin(word, style=Style.TONE3, errors="ignore")
                symbols: list[str] = []
                ok = True
                for syl in syllables:
                    piece = pinyin_to_symbols(syl, allowed)
                    if piece is None:
                        ok = False
                        break
                    symbols.extend(piece)
                if not ok:
                    skipped.append(word)
                    continue
                lines.append(word + "\t" + " ".join(symbols))
                entries.add(word)
                phrase_count += 1

    # Character entries over the CJK block.
    char_count = 0
    for cp in range(0x4E00, 0x9FA6):
        char = chr(cp)
        if char in entries:
            continue  # phrase file already provided a (disambiguated) reading
        syllables = lazy_pinyin(char, style=Style.TONE3, errors="ignore")
        if len(syllables) != 1 or syllables[0] == char:
            skipped.append(char)
            continue
        symbols = pinyin_to_symbols(syllables[0], allowed)
        if symbols is None:
            skipped.append(char)
            continue
        lines.append(char + "\t" + " ".join(symbols))
        char_count += 1

    with open(args.output, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")

    print(f"lexicon: {phrase_count} phrases + {char_count} chars -> {args.output}")
    if skipped:
        print(f"skipped {len(skipped)} (no in-vocab reading), e.g.: "
              + " ".join(skipped[:20]), file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
