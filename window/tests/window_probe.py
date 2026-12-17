"""Live-window checks for the window module.

  window_probe.py host <window_host.exe>
      Runs the scenarios against the game-free test host and checks the
      result line it writes.

  window_probe.py game <exe> <window class> [exe args...]
      Launches a real program that quits by itself, puts its window into the
      move modal loop, and checks that it still exits 0 and was not topmost.
"""
import ctypes
import ctypes.wintypes as wt
import re
import subprocess
import sys
import time
from pathlib import Path

user32 = ctypes.windll.user32
user32.FindWindowW.restype = wt.HWND
user32.GetWindowLongPtrW.restype = ctypes.c_ssize_t
user32.GetWindowLongPtrW.argtypes = [wt.HWND, ctypes.c_int]
user32.PostMessageW.argtypes = [wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM]
user32.GetWindowThreadProcessId.argtypes = [wt.HWND, ctypes.POINTER(wt.DWORD)]
user32.GetWindowThreadProcessId.restype = wt.DWORD

WM_SYSCOMMAND, SC_MOVE = 0x0112, 0xF010
WM_CLOSE = 0x0010
GWL_EXSTYLE, WS_EX_TOPMOST = -20, 0x8
GUI_INMOVESIZE = 0x2


class GUITHREADINFO(ctypes.Structure):
    _fields_ = [('cbSize', wt.DWORD), ('flags', wt.DWORD), ('hwndActive', wt.HWND),
                ('hwndFocus', wt.HWND), ('hwndCapture', wt.HWND), ('hwndMenuOwner', wt.HWND),
                ('hwndMoveSize', wt.HWND), ('hwndCaret', wt.HWND), ('rcCaret', wt.RECT)]


def find_window(proc, class_name, timeout=15.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        hwnd = user32.FindWindowW(class_name, None)
        if hwnd:
            pid = wt.DWORD(0)
            user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            if pid.value == proc.pid:
                return hwnd
        if proc.poll() is not None:
            return None
        time.sleep(0.05)
    return None


def enter_move_loop(hwnd):
    """Posts SC_MOVE (system menu > Move) and reports whether the loop began."""
    user32.PostMessageW(hwnd, WM_SYSCOMMAND, SC_MOVE, 0)
    tid = user32.GetWindowThreadProcessId(hwnd, None)
    # The program may still be starting up and not pumping messages yet, so
    # give the posted message a few seconds to be handled.
    deadline = time.time() + 5.0
    while time.time() < deadline:
        info = GUITHREADINFO(ctypes.sizeof(GUITHREADINFO))
        user32.GetGUIThreadInfo(tid, ctypes.byref(info))
        if info.flags & GUI_INMOVESIZE:
            return True
        time.sleep(0.05)
    return False


def wait_exit(proc, timeout):
    try:
        return proc.wait(timeout=timeout)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
        return None


def run_host(exe, name, args, expect, modal=False, close_in_modal=False, allow_skip=False):
    result_file = Path(exe).parent / 'window_host_result.txt'
    if result_file.exists():
        result_file.unlink()
    proc = subprocess.Popen([exe, *args])
    problems = []
    if modal:
        hwnd = find_window(proc, 'WindowHostTest')
        if not hwnd:
            problems.append('window not found')
        else:
            time.sleep(0.5)
            if not enter_move_loop(hwnd):
                problems.append('did not enter the move loop')
            elif close_in_modal:
                # What the taskbar's "Close window" does while the user is dragging.
                user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
    code = wait_exit(proc, 30)
    if code is None:
        problems.append('still running after 30 s')
    elif code != 0:
        problems.append('exit code %s' % code)
    line = result_file.read_text().strip() if result_file.exists() else ''
    fields = dict(re.findall(r'(\w+)=(\S+)', line))
    # A scenario that the desktop would not let run reports SKIP and says why.
    # That is accepted only where the caller allows it (the SendInput scenarios).
    skipped = allow_skip and fields.get('scenario_result') == 'SKIP'
    for key, want in expect.items():
        got = fields.get(key)
        if skipped and key.startswith('scenario_'):
            continue
        if callable(want):
            if got is None or not want(got):
                problems.append('%s=%s' % (key, got))
        elif got != want:
            problems.append('%s=%s, want %s' % (key, got, want))
    status = 'FAIL' if problems else ('SKIP' if skipped else 'PASS')
    print('%-26s %s   [%s]%s' % (name, status, line,
                                 '' if not problems else '  <- ' + '; '.join(problems)))
    return not problems


def host_mode(exe):
    ok = True
    ok &= run_host(exe, 'windowed', ['--frames=60'],
                   {'client': '800x450', 'topmost': '0', 'fullscreen': '0',
                    'focus_ok': '1', 'late_events': '0'})
    ok &= run_host(exe, 'modal-close', ['--frames=100000'],
                   {'frames': lambda v: int(v) < 100000}, modal=True, close_in_modal=True)
    ok &= run_host(exe, 'modal-quit', ['--frames=200'],
                   {'modal_frames': lambda v: int(v) > 0}, modal=True)
    ok &= run_host(exe, 'fullscreen-then-windowed', ['-fullscreen', '--toggle-at=30', '--frames=90'],
                   {'fullscreen': '0', 'client': '800x450'})
    # Fit-to-work-area: the visible frame must sit flush with the work area,
    # whether the window starts that way or first appears on leaving fullscreen.
    ok &= run_host(exe, 'fit', ['-aspect', '16:9', '--frames=60'], {'fit_gap': '0'})
    ok &= run_host(exe, 'fit-after-fullscreen',
                   ['-aspect', '16:9', '-fullscreen', '--toggle-at=30', '--frames=90'],
                   {'fit_gap': '0', 'fullscreen': '0'})
    ok &= run_host(exe, 'dpi-unaware', ['--dpi-unaware', '--frames=30'], {'dpi': '1.00'})
    ok &= run_host(exe, 'minimize', ['--minimize-at=20', '--frames=80'],
                   {'frames': '80', 'minimized': '1'})
    ok &= run_host(exe, 'cursor-hidden', ['--scenario=cursor-hidden'],
                   {'scenario_result': 'PASS'})
    ok &= run_host(exe, 'clipboard', ['--scenario=clipboard'],
                   {'scenario_result': 'PASS'}, allow_skip=True)
    ok &= run_host(exe, 'cursor-shape', ['--scenario=cursor-shape'],
                   {'scenario_result': 'PASS'})
    ok &= run_host(exe, 'cursor-image', ['--scenario=cursor-image'],
                   {'scenario_result': 'PASS'})
    # These two move the real pointer and press real keys; they need the
    # interactive desktop, and SKIP (with the reason) when it will not allow it.
    ok &= run_host(exe, 'input', ['--scenario=input'],
                   {'scenario_result': 'PASS', 'late_events': '0'}, allow_skip=True)
    ok &= run_host(exe, 'focus-loss-releases', ['--scenario=focus-loss-releases'],
                   {'scenario_result': 'PASS', 'late_events': '0'}, allow_skip=True)
    return ok


def game_mode(exe, class_name, args):
    log = open(Path(exe).parent / 'window_probe_game.log', 'w')
    proc = subprocess.Popen([exe, *args], stdout=log, stderr=log)
    hwnd = find_window(proc, class_name)
    if not hwnd:
        proc.kill()
        print('game: FAIL  <- window of class %s not found' % class_name)
        return False
    time.sleep(1.5)
    topmost = bool(user32.GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOPMOST)
    in_loop = enter_move_loop(hwnd)
    code = wait_exit(proc, 40)
    log.close()
    problems = []
    if topmost:
        problems.append('window is topmost')
    if not in_loop:
        problems.append('did not enter the move loop')
    if code is None:
        problems.append('still running after 40 s')
    elif code != 0:
        problems.append('exit code %s' % code)
    print('game: %s%s' % ('PASS' if not problems else 'FAIL',
                          '' if not problems else '  <- ' + '; '.join(problems)))
    return not problems


if __name__ == '__main__':
    if len(sys.argv) >= 3 and sys.argv[1] == 'host':
        sys.exit(0 if host_mode(sys.argv[2]) else 1)
    if len(sys.argv) >= 4 and sys.argv[1] == 'game':
        sys.exit(0 if game_mode(sys.argv[2], sys.argv[3], sys.argv[4:]) else 1)
    sys.exit(__doc__)
