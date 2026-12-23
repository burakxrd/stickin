//
// RetryGate: when a tile may log on by itself again after a failed logon
// from the USB key, and when that failure is written to the event log.
//
// Any failed logon (locked or disabled account, logon hours, ...) stops
// autologon, so the same failure is not sent again in a loop. Only the tile
// user's own stick, plugged in again, lifts that (a stick with another
// user's key, or a copy, does not). Event 102 is written once per such
// plug-in: pressing the tile's button again and failing the same way is not
// logged again.
//
// Invariant: when not suppressed, the log is armed. So a tile that is not
// suppressed needs no look at the sticks on a plug-in.
//
// Header only and free of Windows calls so the tests can drive it.

#pragma once

namespace usbkey
{
    class RetryGate
    {
    public:
        // A logon from the key failed. Turns autologon off. Returns true if
        // this failure is to be logged (the first since the own stick was
        // last plugged in).
        bool OnFailure()
        {
            _fSuppressed = true;
            const bool fLog = _fLogArmed;
            _fLogArmed = false;
            return fLog;
        }

        // A key stick was plugged in. fOwnKey: it holds this user's own key
        // (the key file names the user and the serial matches the record).
        // Returns true if autologon was off and is on again.
        bool OnInsert(bool fOwnKey)
        {
            if (!fOwnKey)
            {
                return false;
            }
            const bool fWasSuppressed = _fSuppressed;
            _fSuppressed = false;
            _fLogArmed = true;
            return fWasSuppressed;
        }

        bool IsSuppressed() const { return _fSuppressed; }

    private:
        bool _fSuppressed = false;
        bool _fLogArmed = true;
    };
}
