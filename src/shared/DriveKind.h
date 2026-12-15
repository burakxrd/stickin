//
// DriveKind: sorts a drive into "USB stick", "removable but not USB" (for
// example an SD card reader built into the PC) or "not a key drive".
//
// The key tool lists both kinds of removable drive, but warns before it puts
// a key on one that is not on the USB bus. The provider accepts both, as it
// always has; only the tool's warning is new.
//
// Header only and free of Windows calls so the tests can drive it.

#pragma once

namespace usbkey
{
    // Same values as DRIVE_REMOVABLE and DRIVE_FIXED (checked in UsbKey.cpp).
    constexpr unsigned kDriveTypeRemovable = 2;
    constexpr unsigned kDriveTypeFixed = 3;

    enum class DriveKind
    {
        NotKeyDrive,      // the Windows drive, a network or CD drive, or an internal disk
        UsbStick,         // on the USB bus
        RemovableNotUsb,  // removable, but not on the USB bus (or the bus is unknown)
    };

    // fWindowsVolume: the drive holds Windows. driveType: GetDriveTypeW.
    // fBusKnown: the storage query succeeded. fUsbBus: it said BusTypeUsb.
    inline DriveKind ClassifyDrive(bool fWindowsVolume, unsigned driveType, bool fBusKnown, bool fUsbBus)
    {
        if (fWindowsVolume)
        {
            return DriveKind::NotKeyDrive;
        }
        const bool fUsb = fBusKnown && fUsbBus;
        if (driveType == kDriveTypeRemovable)
        {
            return fUsb ? DriveKind::UsbStick : DriveKind::RemovableNotUsb;
        }
        if (driveType == kDriveTypeFixed)
        {
            return fUsb ? DriveKind::UsbStick : DriveKind::NotKeyDrive;
        }
        return DriveKind::NotKeyDrive;
    }
}
