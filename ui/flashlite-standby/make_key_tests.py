#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Original AVM1 fixtures for Clear and the right soft key."""
import sys
from pathlib import Path

from make_corpus import action, fs, function2
from swfgen.avm1 import Assembler
from swfgen.core import click_button, edit, movie, place, shape, tag


def edit_movie():
    # The button reports the bound variable, independently of the player's
    # keyboard trace. Select after moving down from the input field.
    report = (Assembler().push('digits').op('get_variable')
              .push('TestDigits', 2).op('fscommand2').op('pop'))
    return movie(7, 15, 1, [
        edit(1, 'hint', initial='Down, 1 2 3, Clear, Down, Select'),
        place(1, 1, 10, 12),
        edit(2, 'digits', 200, 24, editable=True),
        place(2, 2, 20, 56, name='field'),
        shape(3, 48, (40, 125, 190, 255)),
        click_button(4, 3, [(1 << 3, report.assemble())]),
        place(4, 4, 96, 112),
        edit(5, 'label', initial='Select to report digits'),
        place(5, 5, 60, 170),
        tag(1),
    ])


def soft_movie():
    # Key.addListener(_root). Keep both codes on screen for manual checks.
    main = fs(Assembler(), 'status', 'SetSoftKeys', 'Left', 'Hold')
    tags = [edit(1, 'hint', initial='Hold F2, then release (soft2)'),
            place(1, 1, 10, 12)]
    for i, event in enumerate(('Down', 'Up'), 2):
        tags += [edit(i, event, initial=event + ': -'), place(i, i, 20, 32 * i)]
        body = (Assembler().push('_root').op('get_variable').push(event, event + ': ')
                .push(0, 'Key').op('get_variable').push('getCode').op('call_method')
                .op('string_add').op('set_member'))
        body.push('_root').op('get_variable').push(event).op('get_member')
        body.push('TestKey', 2).op('fscommand2').op('pop')
        main.push('_root').op('get_variable').push('onKey' + event)
        main.items.append(('raw', function2(body.assemble())))
        main.op('set_member')
    main.push('_root').op('get_variable').push(1, 'Key').op('get_variable')
    main.push('addListener').op('call_method').op('pop')
    return movie(7, 15, 1, tags + [action(main), tag(1)])


if __name__ == '__main__':
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    (out / 'fl_edit.swf').write_bytes(edit_movie())
    (out / 'fl_soft.swf').write_bytes(soft_movie())
