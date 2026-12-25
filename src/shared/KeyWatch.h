//
// KeyWatch: turns what the watcher sees at each look (which drives hold a
// key, which did not answer in time) into "a key stick was plugged in" and
// "the tiles need another look".
//
// A drive that does not answer is not a drive that is gone. If it were, a
// key stick that is slow for a moment would look unplugged and then plugged
// in again, and would sign in with nobody at the machine. So such a drive
// keeps its last known state until it answers or its letter disappears.
//
// A drive that was already waiting for an answer while the insert gate was
// closed (start-up, wake; see InsertGate.h) does not count as plugged in
// when it answers later, however long that takes.
//
// Masks: bit n = drive letter 'A'+n. Header only and free of Windows calls
// so the tests can drive it.

#pragma once

namespace usbkey
{
    class KeyWatch
    {
    public:
        struct Change
        {
            bool          fKeysChanged;  // the set of key sticks changed
            bool          fRefresh;      // the tiles should check the key again
            unsigned long dwAdded;       // key sticks that were not there before
            unsigned long dwInserted;    // those of dwAdded that count as plugged in
        };

        // dwKeys: drives that hold a key. dwUnknown: drives that did not
        // answer. A letter in neither is gone or holds no key. fGateOpen:
        // InsertGate lets a new stick count as plugged in.
        Change Update(unsigned long dwKeys, unsigned long dwUnknown, bool fGateOpen)
        {
            dwKeys &= ~dwUnknown;
            const unsigned long dwNow = dwKeys | (dwUnknown & _dwKeys);
            Change c = {};
            c.dwAdded = dwNow & ~_dwKeys;
            c.dwInserted = fGateOpen ? (c.dwAdded & ~_dwWaits) : 0;
            c.fKeysChanged = dwNow != _dwKeys;
            // A known key stick that answers again: a tile may still say
            // that the drive does not respond.
            c.fRefresh = c.fKeysChanged || (dwKeys & _dwUnknown) != 0;

            _dwWaits = dwUnknown & (fGateOpen ? _dwWaits : ~0ul);
            _dwUnknown = dwUnknown;
            _dwKeys = dwNow;
            return c;
        }

        unsigned long Keys() const { return _dwKeys; }

    private:
        unsigned long _dwKeys = 0;
        unsigned long _dwUnknown = 0;  // did not answer at the last look
        unsigned long _dwWaits = 0;    // of those, seen while the gate was closed
    };
}
