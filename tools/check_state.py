#!/usr/bin/env python3
"""Lists data members of the emulated hardware that the save state does not include.

Run from the project root after adding a member to a core class: anything listed here is lost
across a save / load unless it is deliberately left out (see ALLOWED).
"""
import re
import sys

FILES = ['video', 'blitter', 'linedraw', 'audio', 'ps2', 'sd_card', 'serial', 'machine']
# Deliberately not saved: host settings, debugger state, the card image, per-cycle scratch.
ALLOWED = {
    'audio': {'mute_', 'out_rate_'},
    'serial': {'in_', 'out_'},
    'sd_card': {'io_error_', 'path_', 'read_only_', 'sdhc_', 'sectors_', 'sectors_read_', 'sectors_written_'},
    'machine': {'breakpoint_count_', 'breakpoint_hit_', 'breakpoints_', 'joy_', 'linecop_deferred_', 'linecop_deferring_', 'last_line_', 'nmi_prev_',
                'pending_stop_', 'stop_on_', 'stop_reason_', 'video_access_', 'watch_active_', 'watchpoints_'},
}
MEMBER = re.compile(r'^\s+(?:mutable\s+)?[A-Za-z_:<>, 0-9]+?\s+([a-z_0-9]+_)\s*(?:=|\{|;|\[)', re.M)
STATE_FN = re.compile(r'::state\(StateIO& io\) \{(.*?)\n\}', re.S)

missing = 0
for f in FILES:
    members = set(MEMBER.findall(open(f'core/{f}.h').read()))
    saved = set()
    for body in STATE_FN.findall(open(f'core/{f}.cpp').read()):
        saved |= set(re.findall(r'([a-z_0-9]+_)\b', body))
    left = sorted(members - saved - ALLOWED.get(f, set()))
    if left:
        print(f'{f}: not in the save state: {", ".join(left)}')
        missing += len(left)
print('save state covers every member' if not missing else f'{missing} member(s) missing')
sys.exit(1 if missing else 0)
