
import ctypes as c
from ctypes import wintypes as w
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import time
import wave

project = Path(__file__).resolve().parents[1]
exe = project.parent / 'tdesktop/out/MinSizeRel/AyuGram.exe'
dll = project / 'vs-smoke/MinSizeRel/AyuCallStudio.dll'
work = Path(tempfile.mkdtemp(prefix='ayu-callstudio-'))
(work / 'plugins').mkdir()
(work / 'logs').mkdir()
wav = work / 'fixture.wav'
with wave.open(str(wav), 'wb') as audio:
    audio.setparams((2, 2, 8000, 0, 'NONE', 'not compressed'))
    audio.writeframes(struct.pack('<hh', 3000, 1000) * 800)

env = os.environ.copy()
env['AYU_STUDIO_SMOKE_WAV'] = str(wav)
plugin = c.WinDLL(str(dll))
user = c.WinDLL('user32', use_last_error=True)
user.GetWindowThreadProcessId.argtypes = [w.HWND, c.POINTER(w.DWORD)]
user.GetWindowThreadProcessId.restype = w.DWORD
user.GetClassNameW.argtypes = [w.HWND, w.LPWSTR, c.c_int]
user.IsWindowVisible.argtypes = [w.HWND]
user.SetWindowsHookExW.argtypes = [c.c_int, c.c_void_p, w.HINSTANCE, w.DWORD]
user.SetWindowsHookExW.restype = w.HANDLE
user.UnhookWindowsHookEx.argtypes = [w.HANDLE]
user.SendMessageTimeoutW.argtypes = [w.HWND, w.UINT, w.WPARAM, w.LPARAM, w.UINT, w.UINT, c.POINTER(c.c_size_t)]
user.SendMessageTimeoutW.restype = w.LPARAM
callback = c.WINFUNCTYPE(w.BOOL, w.HWND, w.LPARAM)
process = subprocess.Popen([str(exe), '-many', '-workdir', str(work)], cwd=work, env=env)
hook = None

def window():
    found = []

    @callback
    def visit(hwnd, _):
        pid = w.DWORD()
        thread = user.GetWindowThreadProcessId(hwnd, c.byref(pid))
        name = c.create_unicode_buffer(256)
        user.GetClassNameW(hwnd, name, 256)
        if pid.value == process.pid and user.IsWindowVisible(hwnd) and name.value.startswith('Qt'):
            found.append((hwnd, thread))
        return True

    user.EnumWindows(visit, 0)
    return found[0] if found else (None, None)

try:
    hwnd = None
    for attempt in range(120):
        if process.poll() is not None:
            raise RuntimeError(f'AyuGram exited with status {process.returncode}')
        hwnd, thread = window()
        if hwnd:
            break
        time.sleep(.2)
    if not hwnd:
        raise RuntimeError(f'AyuGram did not open a window. Log directory: {work}')
    hook = user.SetWindowsHookExW(4, c.cast(plugin.studioSmoke, c.c_void_p), plugin._handle, thread)
    if not hook:
        raise c.WinError(c.get_last_error())
    reply = c.c_size_t()
    if not user.SendMessageTimeoutW(hwnd, 0x8000 + 0x59, 0, 0, 2, 5000, c.byref(reply)):
        raise c.WinError(c.get_last_error())
    report = work / 'studio-smoke.txt'
    for attempt in range(100):
        if report.is_file() and report.stat().st_size:
            result = report.read_text(encoding='ascii')
            print(result)
            print('Artifacts:', work)
            if not result.startswith('PASS:'):
                raise RuntimeError(result)
            break
        if process.poll() is not None:
            raise RuntimeError(f'AyuGram exited with status {process.returncode}. Log directory: {work}')
        time.sleep(.2)
    else:
        raise RuntimeError(f'No report. Log directory: {work}')
finally:
    if hook:
        user.UnhookWindowsHookEx(hook)
    if process.poll() is None:
        process.terminate()
        process.wait(timeout=10)
