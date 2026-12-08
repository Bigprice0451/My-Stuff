"""Resize an idle, windowed Lost Legacy client to 95%, then restore its size.

This bounded manual fixture tests runtime recreation without changing monitor,
driver, HDR or full-screen settings. It validates the exact process and window,
records geometry before mutation, and restores it even on failure.
"""
import argparse
import ctypes as ct
from ctypes import wintypes as wt
import json
from pathlib import Path
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('pid', type=int)
parser.add_argument('hwnd', type=int)
parser.add_argument('--output', type=Path, required=True)
args = parser.parse_args()
user = ct.WinDLL('user32', use_last_error=True)
kernel = ct.WinDLL('kernel32', use_last_error=True)
user.SetProcessDpiAwarenessContext.argtypes = [ct.c_void_p]
user.SetProcessDpiAwarenessContext(-4)
user.GetWindowThreadProcessId.argtypes = [wt.HWND, ct.POINTER(wt.DWORD)]
user.GetWindowRect.argtypes = [wt.HWND, ct.POINTER(wt.RECT)]
user.GetClientRect.argtypes = [wt.HWND, ct.POINTER(wt.RECT)]
user.GetWindowLongPtrW.argtypes = [wt.HWND, ct.c_int]
user.GetWindowLongPtrW.restype = ct.c_ssize_t
user.GetDpiForWindow.argtypes = [wt.HWND]
user.GetDpiForWindow.restype = wt.UINT
user.GetForegroundWindow.restype = wt.HWND
user.AdjustWindowRectExForDpi.argtypes = [ct.POINTER(wt.RECT), wt.DWORD, wt.BOOL, wt.DWORD, wt.UINT]
user.SetWindowPos.argtypes = [wt.HWND, wt.HWND, ct.c_int, ct.c_int, ct.c_int, ct.c_int, wt.UINT]
user.SendMessageTimeoutW.argtypes = [wt.HWND, wt.UINT, ct.c_size_t, ct.c_ssize_t, wt.UINT, wt.UINT, ct.POINTER(ct.c_size_t)]
kernel.OpenProcess.argtypes = [wt.DWORD, wt.BOOL, wt.DWORD]
kernel.OpenProcess.restype = wt.HANDLE
kernel.QueryFullProcessImageNameW.argtypes = [wt.HANDLE, wt.DWORD, wt.LPWSTR, ct.POINTER(wt.DWORD)]
kernel.CloseHandle.argtypes = [wt.HANDLE]
process = kernel.OpenProcess(0x1000, False, args.pid)
if not process: raise ct.WinError(ct.get_last_error())
try:
    path = ct.create_unicode_buffer(32768)
    length = wt.DWORD(len(path))
    if not kernel.QueryFullProcessImageNameW(process, 0, path, ct.byref(length)):
        raise ct.WinError(ct.get_last_error())
    if Path(path.value) != Path(r'Z:\SteamLibrary\steamapps\common\Uncharted Legacy of Thieves Collection\tll.exe'):
        raise ValueError('Unexpected process path')
finally:
    kernel.CloseHandle(process)

def validate_window():
    owner = wt.DWORD()
    if not user.GetWindowThreadProcessId(args.hwnd, ct.byref(owner)) or owner.value != args.pid:
        raise ValueError('The supplied window no longer belongs to this game process')

def geometry():
    validate_window()
    outer, client = wt.RECT(), wt.RECT()
    if not user.GetWindowRect(args.hwnd, ct.byref(outer)) or not user.GetClientRect(args.hwnd, ct.byref(client)):
        raise ct.WinError(ct.get_last_error())
    return dict(outer=[outer.left, outer.top, outer.right, outer.bottom],
                client=[client.right-client.left, client.bottom-client.top])

def set_outer(rect):
    validate_window()
    if not user.SetWindowPos(args.hwnd, None, rect[0], rect[1], rect[2]-rect[0], rect[3]-rect[1], 0x14):
        raise ct.WinError(ct.get_last_error())
    result = ct.c_size_t()
    if not user.SendMessageTimeoutW(args.hwnd, 0x232, 0, 0, 2, 2000, ct.byref(result)):
        raise ct.WinError(ct.get_last_error())

before = geometry()
style, extended = user.GetWindowLongPtrW(args.hwnd, -16), user.GetWindowLongPtrW(args.hwnd, -20)
if not style & 0x00C00000 or user.GetForegroundWindow() != args.hwnd:
    raise ValueError('Start with the windowed game already foreground')
width, height = before['client']
if not 1000 <= width <= 4000 or not 600 <= height <= 2400:
    raise ValueError('Unexpected client size')
requested = [round(width*0.95), round(height*0.95)]
rect = wt.RECT(0, 0, *requested)
if not user.AdjustWindowRectExForDpi(ct.byref(rect), style, False, extended, user.GetDpiForWindow(args.hwnd)):
    raise ct.WinError(ct.get_last_error())
left, top = before['outer'][:2]
report = dict(pid=args.pid, hwnd=args.hwnd, before=before, requested=requested, status='prepared')
args.output.parent.mkdir(parents=True, exist_ok=True)
if args.output.exists(): raise ValueError('Refusing to overwrite an earlier test report')

def save():
    args.output.write_text(json.dumps(report, indent=2))

save()
try:
    set_outer([left, top, left+rect.right-rect.left, top+rect.bottom-rect.top])
    time.sleep(1)
    report['resized'] = geometry()
    assert report['resized']['client'] == requested
finally:
    set_outer(before['outer'])
    time.sleep(1)
    report['restored'] = geometry()
    report['status'] = 'restored' if report['restored'] == before else 'restore mismatch'
    save()
assert report['status'] == 'restored'
print(json.dumps(report, indent=2))
