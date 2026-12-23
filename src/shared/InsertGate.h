//
// InsertGate: decides whether a key stick that just showed up counts as
// "plugged in now", which logs on at once without the curtain.
//
// Windows announces USB sticks again after sleep or hibernation, and at
// start-up a stick can be mounted some seconds after the lock screen. In
// both cases nobody plugged anything in, so the stick must not log on by
// itself. The gate stays closed for kGraceMs of awake time after the watcher
// starts and after every sleep. A stick that appears then is still used, but
// only once the user lifts the curtain.
//
// Sleep is noticed by comparing two clocks: the awake clock
// (QueryUnbiasedInterruptTime) stops while the machine sleeps or hibernates,
// the interrupt time keeps going. The system time is not used: time sync
// moves it against the other two by a second or more now and then (every
// minute or two in a VM), which closed the gate with no sleep at all.
//
// Header only and free of Windows calls so the tests can drive it with
// made-up times.

#pragma once

namespace usbkey
{
    class InsertGate
    {
    public:
        static constexpr unsigned long long kGraceMs = 20000;
        static constexpr unsigned long long kSleepJumpMs = 2000;

        // All times in milliseconds. awakeMs: time the machine was awake;
        // tickMs: time since start-up, sleep included (interrupt time).
        void Start(unsigned long long awakeMs, unsigned long long tickMs)
        {
            _tickBias = tickMs - awakeMs;
            _closedAt = awakeMs;
        }

        // Call on every watcher pass, before looking at the drives.
        // Returns true when a sleep was seen; the gate is closed again from now.
        bool Tick(unsigned long long awakeMs, unsigned long long tickMs)
        {
            bool fJump = _Moved(_tickBias, tickMs - awakeMs);
            if (fJump)
            {
                _closedAt = awakeMs;
            }
            return fJump;
        }

        bool IsOpen(unsigned long long awakeMs) const
        {
            return awakeMs - _closedAt >= kGraceMs;
        }

    private:
        // The clocks drift a little against each other, so only a big step
        // counts. The bias follows the drift between passes.
        static bool _Moved(unsigned long long& bias, unsigned long long now)
        {
            unsigned long long diff = now > bias ? now - bias : bias - now;
            bias = now;
            return diff >= kSleepJumpMs;
        }

        unsigned long long _tickBias = 0;
        unsigned long long _closedAt = 0;
    };
}
