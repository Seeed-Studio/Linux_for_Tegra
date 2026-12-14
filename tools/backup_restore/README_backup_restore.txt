************************************************************************
                              Linux for Jetson
                   Backup - restore tool for Jetson
                                   README
************************************************************************
The NVIDIA Jetson Linux package provides a tool to create a backup image and restore
a Jetson device using the backup image.

Requirements:
- Automount of new external storage devices must be temporarily disabled during
  backing up and restoring. On most distributions of Debian-based Linux, you can
  do this using the following command:
      $ systemctl stop udisks2.service
- Run this script to install the right dependencies:
      $ sudo tools/l4t_flash_prerequisites.sh # For Debian-based Linux
- This tool requires the host to have "nfs-kernel-server" service running:
      $ sudo service nfs-kernel-server start


Workflow 1: To create a backup image to host storage

Steps:
- Make sure you have only ONE Jetson device in recovery mode plugged in the host
- Run this command from the Linux_for_Tegra folder:
      $ sudo ./tools/backup_restore/l4t_backup_restore.sh [ -e <devname> ] -b <board-name>
  Where <board-name> is the same value as is used in the flash.sh command.
  <devname> (optional) indicates the device to be backed up.
  Use ":" to separate devices when you specify multiple devices.
  For example, use "-e mmcblk0:nvme0n1" to back up both mmcblk0 and nvme0n1.
  (See more details in the table of device names in the "Introduction"
  topic of Jetson Linux Developer Guide).

- If this command completes successfully, a backup image is stored in
  Linux_for_Tegra/tools/backup_restore/images.


Workflow 2: To restore a Jetson using a backup image

Steps:
- Make sure you have only ONE device in recovery mode plugged in the host
- Make sure a backup image is present in Linux_for_Tegra/tools/backup_restore/images
- Run this command from the Linux_for_Tegra folder:
      $ sudo ./tools/backup_restore/l4t_backup_restore.sh [ -e <devname> ] -r <board-name>
  Where <board-name> is the same value as is used in used in the flash.sh command.
  <devname> (optional) indicates the device to be backed up.
  Use ":" to separate devices when you specify multiple devices.
  For example, use "-e mmcblk0:nvme0n1" to back up both mmcblk0 and nvme0n1.
  (See more details in the table of device names in the "Introduction"
  topic of Jetson Linux Developer Guide)

Workflow 3: To massflash the backup image

Steps:
- Make sure you have only ONE device in recovery mode plugged in the host
- Run this command from the Linux_for_Tegra folder:
      $ sudo ./tools/backup_restore/l4t_backup_restore.sh -b -c <board-name>
  Where <board-name> are similar to the corresponding variables used
  in the flash.sh command. (See more details in the official documentation's
  board name table).
  Be aware that this massflash workflow does not support multiple external storage devices.
  For example, you cannot do "-e nvme0n1:sda -b -c".
- If this command completes successfully, an initrd flash image  is stored in
Linux_for_Tegra/tools/kernel_flash/images.
- Put the device in recovery mode again and generate a massflash package using backup image:
      $ sudo ./tools/kernel_flash/l4t_initrd_flash.sh --use-backup-image --no-flash --network usb0 --massflash <x> <board-name> internal
  Where <x> is the highest possible number of devices to be flashed concurrently.
  <board-name> are similar to the corresponding variables used
  in the flash.sh command. (See more details in the official documentation's
  board name table).
- After generate the massflash image and environment, you can flash new device by putting the device into recovery mode:
      $  sudo ./tools/kernel_flash/l4t_initrd_flash.sh --flash-only --massflash <x> <board-name> internal
  Alternatively, use the generated mfi_<target-board>.tar.gz tarball. More
  detailed instruction can be found in the Initrd flash README.

Workflow 4: To convert existing backup images into a massflash image

Steps:
- Make sure a backup image is present in
  Linux_for_Tegra/tools/backup_restore/images. See Workflow 1 for creating a
  backup image.
- From the Linux_for_Tegra folder, convert the backup for initrd flash.
  No device in recovery mode is required for convert alone:
      $ sudo ./tools/backup_restore/l4t_backup_restore.sh -c <board-name>
  If the backup contains one external storage device, you can specify it with
  -e. Multiple external storage devices are not supported by this workflow.
  For example, you cannot use "-e nvme0n1:sda" with -c.
  Where <board-name> is the same value as is used in the flash.sh command.
- If this command completes successfully, initrd flash images are stored in
  Linux_for_Tegra/tools/kernel_flash/images. For unified flash, a package is
  also stored in Linux_for_Tegra/tools/backup_restore/flash-images.
- Put the device in recovery mode and generate a massflash package using the
  converted backup image:
      $ sudo ./tools/kernel_flash/l4t_initrd_flash.sh --use-backup-image --no-flash --network usb0 --massflash <x> <board-name> internal
  Where <x> is the highest possible number of devices to be flashed
  concurrently.
- After generating the massflash image and environment, flash new devices by
  putting them into recovery mode and running:
      $ sudo ./tools/kernel_flash/l4t_initrd_flash.sh --flash-only --massflash <x> <board-name> internal


Workflow 5: To install raw disk image to eMMC

Steps:
- Make sure you have only ONE device in recovery mode plugged in the host
- Make sure you have a raw disk image that is captured direclty from disk
  by using "dd" or other similar commands. For example, using "dd" command
  $ sudo dd if=/dev/mmcblk0 of=raw_disk.img
- Run this command from the Linux_for_Tegra folder:
      $ sudo ./tools/backup_restore/l4t_backup_restore.sh -r --raw-image <path to your raw disk image> <board-name>
  Where <board-name> is the same value as is used in used in the flash.sh
  command.
  For example, install raw disk image to Jetson Xavier NX eMMC:
  $ sudo ./tools/backup_restore/l4t_backup_restore.sh -r --raw-image raw_disk.img jetson-xavier-nx-devkit-emmc

