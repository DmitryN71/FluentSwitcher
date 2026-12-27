
inline void AllowAccessibilityShortcutKeys(bool bAllowKeys) {
    static bool s_saved = false;
    static STICKYKEYS s_origSticky = { sizeof(STICKYKEYS), 0 };
    static TOGGLEKEYS s_origToggle = { sizeof(TOGGLEKEYS), 0 };
    static FILTERKEYS s_origFilter = { sizeof(FILTERKEYS), 0 };

    if (bAllowKeys) {
        if (!s_saved) return;
        SystemParametersInfo(SPI_SETSTICKYKEYS, sizeof(STICKYKEYS), &s_origSticky, 0);
        SystemParametersInfo(SPI_SETTOGGLEKEYS, sizeof(TOGGLEKEYS), &s_origToggle, 0);
        SystemParametersInfo(SPI_SETFILTERKEYS, sizeof(FILTERKEYS), &s_origFilter, 0);
        s_saved = false;
        return;
    }

    STICKYKEYS curSticky = { sizeof(STICKYKEYS), 0 };
    TOGGLEKEYS curToggle = { sizeof(TOGGLEKEYS), 0 };
    FILTERKEYS curFilter = { sizeof(FILTERKEYS), 0 };
    SystemParametersInfo(SPI_GETSTICKYKEYS, sizeof(STICKYKEYS), &curSticky, 0);
    SystemParametersInfo(SPI_GETTOGGLEKEYS, sizeof(TOGGLEKEYS), &curToggle, 0);
    SystemParametersInfo(SPI_GETFILTERKEYS, sizeof(FILTERKEYS), &curFilter, 0);

    if (!s_saved) {
        s_origSticky = curSticky;
        s_origToggle = curToggle;
        s_origFilter = curFilter;
        s_saved = true;
    }

    // Disable StickyKeys/etc shortcuts but if the accessibility feature is on,
    // then leave the settings alone as its probably being usefully used
    STICKYKEYS skOff = curSticky;
    if ((skOff.dwFlags & SKF_STICKYKEYSON) == 0) {
        skOff.dwFlags &= ~SKF_HOTKEYACTIVE;
        skOff.dwFlags &= ~SKF_CONFIRMHOTKEY;
        SystemParametersInfo(SPI_SETSTICKYKEYS, sizeof(STICKYKEYS), &skOff, 0);
    }

    TOGGLEKEYS tkOff = curToggle;
    if ((tkOff.dwFlags & TKF_TOGGLEKEYSON) == 0) {
        tkOff.dwFlags &= ~TKF_HOTKEYACTIVE;
        tkOff.dwFlags &= ~TKF_CONFIRMHOTKEY;
        SystemParametersInfo(SPI_SETTOGGLEKEYS, sizeof(TOGGLEKEYS), &tkOff, 0);
    }

    FILTERKEYS fkOff = curFilter;
    if ((fkOff.dwFlags & FKF_FILTERKEYSON) == 0) {
        fkOff.dwFlags &= ~FKF_HOTKEYACTIVE;
        fkOff.dwFlags &= ~FKF_CONFIRMHOTKEY;
        SystemParametersInfo(SPI_SETFILTERKEYS, sizeof(FILTERKEYS), &fkOff, 0);
    }
}