"""Remove the disposable settings of one completed store_media_host capture."""
import sys
import winreg

pid = sys.argv[1]
assert pid.isascii() and pid.isdecimal() and 0 < int(pid) < 2**32
path = 'Software\\OpenMailStudioMediaCapture\\' + pid


def remove(path):
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, path, 0, winreg.KEY_ALL_ACCESS) as key:
            children = [winreg.EnumKey(key, i) for i in range(winreg.QueryInfoKey(key)[0])]
        for child in children:
            remove(path + '\\' + child)
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, path)
    except FileNotFoundError:
        pass


remove(path)
