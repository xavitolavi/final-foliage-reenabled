"""Which game build the shader tools work on: set FF_GAME=1004 for game 1.0.0.4 (default 1005 = game 1.0.0.5).

1.0.0.5 keeps the original folders; other builds get a suffix: extract/shaders1004, build/bend1004, build/pak1004."""
import os

GAME = os.environ.get('FF_GAME', '1005')
if GAME not in ('1005', '1004'):
    raise SystemExit('FF_GAME must be 1005 or 1004, not %r' % GAME)
SUF = '' if GAME == '1005' else GAME


def path(P, kind):
    return os.path.join(P, {'shaders': 'extract/shaders', 'bend': 'build/bend', 'pak': 'build/pak'}[kind] + SUF)
