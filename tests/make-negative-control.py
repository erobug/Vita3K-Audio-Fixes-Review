#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Generate the "before the fix" copies of the two models, for the negative control.

Why this exists
---------------
Every suite in this directory is an independent model of the production logic, not
code linked against Vita3K.  A model can therefore drift from production and still
print PASS — which is exactly the weakness the R30 review pointed at, and which had
already happened to both of these files before this round.

So a new assertion is only worth something if it fails when the fix it describes is
removed.  This script produces that comparison automatically: it takes the current
model, reverts the three R30 behaviours, and writes the result next to the original.
`run-negative-control.bat` then expects those copies to go red.

What gets reverted
------------------
  1. envelope.cpp    `int64_t total_ms`   -> `int32_t`, restoring the narrowing that
                     made any release longer than INT32_MAX ms divide by a negative
                     number.
  2. scheduler.cpp   `!release_owned`     -> `!finished && !release_owned`, restoring
                     the gate that let a player's completion short-circuit the mute.
  3. scheduler.cpp   the snapshot recheck before `memset(products)`, restoring the
                     window where a voice released by an earlier callback still had
                     its chain run and a block delivered.

Anything that still passes in both copies is not testing its fix.
"""
import io
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def read(name):
    with io.open(os.path.join(HERE, name), encoding='utf-8', newline='') as fh:
        return fh.read()


def write(name, text):
    with io.open(os.path.join(HERE, name), 'w', encoding='utf-8', newline='') as fh:
        fh.write(text)
    print('  wrote %s' % name)


def revert(text, old, new, label, count=1):
    """Replace exactly `count` occurrences, and stop loudly if the anchor moved."""
    found = text.count(old)
    if found != count:
        sys.exit('  ERROR: %s: expected %d occurrence(s), found %d.\n'
                 '         The model changed; update this script.' % (label, count, found))
    print('  reverted %s' % label)
    return text.replace(old, new, count)


def patch_scheduler():
    src = read('scheduler_release_test.c')

    # 1. the mute gate, back to asking whether the player finished
    src = revert(
        src,
        'if (v->state == FINALIZING && v->is_releasing && !release_owned) {',
        'if (v->state == FINALIZING && v->is_releasing && !r.finished && !release_owned) {',
        'the mute gate')

    # 2. the recheck that skips a voice an earlier callback already took away
    src = revert(
        src,
        """    if (v->state != ACTIVE && v->state != FINALIZING) {
        r.skipped = true;
        return r;
    }
""",
        '',
        'the snapshot recheck')

    write('neg_scheduler.c', src)


def patch_envelope():
    src = read('envelope_release_test.cpp')

    # 3. the narrowing that broke durations above INT32_MAX ms
    src = revert(
        src,
        'const int64_t total_ms = (int64_t)release_msecs;',
        'const int32_t total_ms = (int32_t)release_msecs;',
        'the release duration width')

    write('neg_envelope.cpp', src)


if __name__ == '__main__':
    print('=== generating the reverted models ===')
    patch_scheduler()
    patch_envelope()
    print('=== done: both copies now describe the code before R30 ===')
