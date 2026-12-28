"""Run the synthetic matrix within a Windows job (pywin32, x64).

This limits the test process tree. It does not simulate physical RAM pressure.
"""
import ctypes
from ctypes import wintypes
from pathlib import Path
import runpy
import win32api
import win32job
import win32process


class LogicalProcessor(ctypes.Structure):
    _fields_ = [('mask', ctypes.c_size_t), ('relationship', wintypes.DWORD),
                ('payload', ctypes.c_ulonglong * 2)]


query = ctypes.WinDLL('kernel32', use_last_error=True).GetLogicalProcessorInformation
size = wintypes.DWORD()
query(None, ctypes.byref(size))
entries = (LogicalProcessor * (size.value // ctypes.sizeof(LogicalProcessor)))()
if not query(entries, ctypes.byref(size)):
    raise ctypes.WinError(ctypes.get_last_error())
cores = [p.mask for p in entries if not p.relationship and bin(p.mask).count('1') == 2]
if len(cores) < 4:
    raise RuntimeError('requires four cores with two logical processors each')
job = win32job.CreateJobObject(None, '')
info = win32job.JobObjectExtendedLimitInformation
limits = win32job.QueryInformationJobObject(job, info)
basic = limits['BasicLimitInformation']
basic['Affinity'] = sum(cores[:4])
basic['LimitFlags'] = win32job.JOB_OBJECT_LIMIT_AFFINITY | win32job.JOB_OBJECT_LIMIT_JOB_MEMORY
limits['JobMemoryLimit'] = 8 << 30
win32job.SetInformationJobObject(job, info, limits)
win32job.AssignProcessToJobObject(job, win32api.GetCurrentProcess())
assert win32process.GetProcessAffinityMask(win32api.GetCurrentProcess())[0] == basic['Affinity']
print('8 GiB tree limit, four core masks', cores[:4], flush=True)
runpy.run_path(str(Path(__file__).with_name('workspace_scale.py')), run_name='__main__')
print('Peak job bytes', win32job.QueryInformationJobObject(job, info)['PeakJobMemoryUsed'])
