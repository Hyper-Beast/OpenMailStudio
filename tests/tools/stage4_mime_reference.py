"""Development only: call the installed classic Office MIME converter on a scratch MSG."""
import ctypes,gc,uuid,winreg
import pythoncom
from win32com.mapi import mapi
from win32com.storagecon import STGM_CREATE,STGM_READWRITE,STGM_SHARE_EXCLUSIVE,STGM_TRANSACTED

def converter():
    # Office Click-to-Run registers the real server in its virtual COM catalog.
    key=r'SOFTWARE\Microsoft\Office\ClickToRun\REGISTRY\MACHINE\Software\Classes\CLSID'
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,key+'\\'+str(mapi.CLSID_IConverterSession)+r'\InprocServer32') as k:
        dll=ctypes.WinDLL(winreg.QueryValueEx(k,'')[0],winmode=0x1100)
    guid=lambda iid:ctypes.create_string_buffer(uuid.UUID(str(iid)).bytes_le)
    ptr=ctypes.c_void_p()
    get=dll.DllGetClassObject
    get.argtypes=[ctypes.c_void_p,ctypes.c_void_p,ctypes.POINTER(ctypes.c_void_p)]
    get.restype=ctypes.c_long
    if get(guid(mapi.CLSID_IConverterSession),guid(pythoncom.IID_IClassFactory),ctypes.byref(ptr))<0:
        raise RuntimeError('Office MIME class factory unavailable')
    try:
        factory=pythoncom.ObjectFromAddress(ptr.value,pythoncom.IID_IClassFactory)
        return factory.CreateInstance(None,mapi.IID_IConverterSession),dll
    finally:
        table=ctypes.cast(ptr,ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
        ctypes.WINFUNCTYPE(ctypes.c_ulong,ctypes.c_void_p)(table[2])(ptr)

def import_mime_file(cv,source,dest):
    assert not dest.exists()
    st=pythoncom.StgCreateDocfile(str(dest),STGM_CREATE|STGM_READWRITE|STGM_SHARE_EXCLUSIVE|STGM_TRANSACTED,0)
    message=mapi.OpenIMsgOnIStg(0,None,st,None,0,mapi.MAPI_UNICODE)
    st.SetClass(pythoncom.MakeIID('{00020D0B-0000-0000-C000-000000000046}'))
    stream=mapi.OpenStreamOnFileW(str(source),0)
    cv.MIMEToMAPI(stream,message,mapi.CCSF_SMTP|mapi.CCSF_INCLUDE_BCC)
    message.SaveChanges(0);st.Commit(0);del stream,message,st;gc.collect()
