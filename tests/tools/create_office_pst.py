"""Create a new unencoded Unicode PST with the classic Outlook provider in a temporary profile.

Development fixture preparation only; never select or change the user's default profile.
"""
from pathlib import Path
import gc
import sys
import uuid
import pywintypes

from win32com.mapi import mapi, mapitags as tags


def create(path):
    profile = 'OpenMailStudio-Test-' + uuid.uuid4().hex
    assert not path.exists() and path.parent.is_dir()
    mapi.MAPIInitialize(None)
    admin = mapi.MAPIAdminProfiles(0)
    admin.CreateProfile(profile, None, 0, 0)
    try:
        svc = admin.AdminServices(profile, None, 0, 0)
        svc.CreateMsgService('MSUPST MS', 'Stage 2 test store', 0, 0)
        rows = svc.GetMsgServiceTable(0).QueryRows(2, 0)
        row, = rows
        uid = pywintypes.IID(dict(row)[tags.PR_SERVICE_UID], True)
        # Microsoft: PidTagPstConfigurationFlags, PST_CONFIG_UNICODE (signed PT_LONG).
        svc.ConfigureMsgService(uid, 0, 0, [(tags.PR_PST_PATH_W, str(path)),
                                            (0x67700003, -2147483648),
                                            (tags.PR_PST_ENCRYPTION, mapi.PSTF_NO_ENCRYPTION)])
        del svc
    finally:
        gc.collect()
        admin.DeleteProfile(profile, 0)
        del admin
    with path.open('rb') as f:
        h = f.read(564)
    assert h[8:10] == b'SM' and int.from_bytes(h[10:12], 'little') == 23 and h[513] == 0
    print('Outlook provider created Unicode v23, unencoded PST:', path.stat().st_size, 'bytes')


if __name__ == '__main__':
    create(Path(sys.argv[1]).resolve())
