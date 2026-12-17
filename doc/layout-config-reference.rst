Layout Configuration Reference
==============================

API Version
-----------

``api-version`` :badge-type:`integer` :badge-state:`required` :badge-since:`0.1.0`
   The API version used in this configuration file. The API version must reflect
   the options being used in the layout configuration file. E.g. when using the
   option ``bootbus`` from the ``mmc`` section, the API version must be at least
   2.

   The provided number must be equal or smaller than the major version of the
   currently used partup executable. This means the partup executable is
   backwards-compatible with previous API versions of layout configuration
   files. An exception are alpha releases with program and API version 0, which
   are never compatible with stable releases starting with 1. See the following
   table for examples of compatible version combinations:

   ===========  ==========================
   API version  Compatible partup versions
   ===========  ==========================
   0            0 only
   1            1, 2, 3, …
   2            2, 3, 4, …
   3            3, 4, 5, …
   ===========  ==========================

   This scalar is mandatory.

Supported Device Types
----------------------

``supported-device-types`` :badge-type:`sequence` :badge-state:`optional` :badge-since:`3.0.0`
   A sequence of supported device type strings. Possible options are:

   -  ``mmc``: MultiMediaCard (MMC) devices, such as SD cards and eMMC.
   -  ``hd``: Hard disk drives, including SSD and NVMe devices.
   -  ``mtd``: Memory Technology Devices (MTD) used as an abstraction layer for
      raw NOR and NAND flash devices.

   The default value is ``[mmc, hd]``.

MMC and HD Options
------------------

Disk Options
............

``disklabel`` :badge-type:`string` :badge-state:`optional`
   Partition table for the device. Currently supported options are ``msdos``
   (default) and ``gpt``.

   Since :ref:`release-2.2.0`, not specifying ``disklabel`` or setting it to
   ``null`` will skip partitioning altogether and omit any overwrite checks. In
   particular, this can be used to flash devices with raw disk images that
   already contain a partition table and associated partitions.

.. _alignment:

``alignment`` :badge-type:`string` :badge-state:`optional` :badge-since:`4.0.0`
   Alignment type of all partitions to be written to the device. This specifies
   how the partitions' start and end sector are placed.

   The following alignment types are currently supported:

   -  ``minimal``/``minimum``: Align partitions to the minimum hardware
      requirements.
   -  ``optimal``/``optimum``: Align partitions on the device for optimal
      performance.

   The default alignment type is ``optimal``.

   If no alignment information can be retrieved from the device, a block size of
   1 MiB is used.

Clean Data
..........

The section ``clean`` contains a sequence of mappings describing where the mmc
device is cleaned outside of partitions. Each entry must contain the
following options:

``offset`` :badge-type:`integer` :badge-type:`string` :badge-since:`0.3.0`
   Offset of the cleaned space.

``size`` :badge-type:`integer` :badge-type:`string` :badge-since:`0.3.0`
   Size of the cleaned space.

   It is possible set a string with a unit after the size number, e.g. ``12kiB``
   or ``34MB``. Possible units are the same as specified by `GNU parted's unit
   command <https://www.gnu.org/software/parted/manual/parted.html#unit>`_. When
   no unit is specified, the default is sectors.

Raw Data
........

The section ``raw`` contains a sequence of mappings describing data that is
written outside of partitions.

Since :ref:`release-2.1.0`, the written output is always being verified by
reading it back from the device and checking it against the input's SHA256 sum,
including any given offsets. The checksum is not being verified when
``--skip-checksums`` is given as a runtime argument. Note, that this checksum is
independent from the input's ``sha256sum`` option. See
:ref:`checksum-verification` for details.

Each raw entry may contain the following options:

``input-offset`` :badge-type:`integer` :badge-type:`string`
   Offset of the input data to be written.

``output-offset`` :badge-type:`integer` :badge-type:`string`
   Offset of the written output data.

``input`` :badge-type:`mapping`
   An input mapping. See :ref:`input-files`.

Partitions
..........

The section ``partitions`` contains a sequence of mappings describing the
contained partitions of an MMC device. Each entry may contain the following
options:

``label`` :badge-type:`string`
   A partition label. The label is set in the filesystem of the partition and in
   the partition table if GPT is used. For raw ext[234] images, providing a
   label overwrites the label included in the filesystem image.
   The default value is ``null``.

``partuuid`` :badge-type:`string`
   The PARTUUID of the partition. Only supported on GPT partitioned devices. A
   random UUID is used by default.

``type`` :badge-type:`string`
   The partition type. May be one of ``primary`` or ``logical``. Note, that with
   the first occurrence of a logical partition the following ones must be
   logical, too. Logical partitions are only supported with the ``msdos``
   partition table.

``filesystem`` :badge-type:`string`
   The filesystem type to use during formatting of the partition.

   It is possible to set ``filesystem`` to ``null``. This is useful for writing
   raw images -- already containing a filesystem -- directly to a partition. For
   additional information see :ref:`supported-file-types`.

   When no filesystem is specified, the default is ``null``.

   .. note::

      Versions prior to partup :ref:`release-4.0.0` used ``fat32`` as the
      default filesystem.

   The following filesystems are currently supported:

   - ``null`` (default)
   - ``ext2``
   - ``ext3``
   - ``ext4``
   - ``fat16`` (Available since: :ref:`release-2.0.0`)
   - ``fat32``

``mkfs-extra-args`` :badge-type:`string` :badge-since:`2.0.0`
   Extra arguments to be passed to mkfs. Note, that the allowed arguments may be
   different, depending on the used filesystem type. See the man page of mkfs
   with the particular filesystem to read up allowed arguments, e.g. ``man
   mkfs.fat``.

``size`` :badge-type:`integer` :badge-type:`string`
   The size of the partition.

   It is possible set a string with a unit after the size number, e.g. ``12kiB``
   or ``34MB``. Possible units are the same as specified by `GNU parted's unit
   command <https://www.gnu.org/software/parted/manual/parted.html#unit>`_. When
   no unit is specified, the default is sectors.

``expand`` :badge-type:`boolean`
   Expands the partition to fill the rest of the flash device. If multiple
   partitions are specified to be expanding, then the space is equally divided
   between them. By default, partitions do not expand.

``offset`` :badge-type:`integer` :badge-type:`string`
   The offset of a partition.

``block-size`` :badge-type:`integer` :badge-type:`string`
   Set the partition size to a multiple of the specified value. The default is
   the device's alignment grain size. This depends on the selected alignment
   type. See :ref:`alignment` for more information.

``flags`` :badge-type:`sequence`
   Set flags for this partition. Flags to be enabled should be provided as a
   sequence of strings. Possible flags are the same as specified by
   `GNU parted's set command <https://www.gnu.org/software/parted/manual/parted.html#set>`_.

``input`` :badge-type:`sequence`
   A sequence of input mappings. See :ref:`input-files`.

MMC-specific Controls
.....................

MMC specific controls can be specified using the keyword ``mmc`` containing a
mapping of the following options:

``hwreset`` :badge-type:`string` :badge-since:`2.0.0`
   Enable or disable the eMMC H/W reset feature with ``enable`` or ``disable``.
   By default, H/W reset is not changed.

   .. warning::
      This is a one-time programmable, irreversible change.

``bootbus`` :badge-type:`string` :badge-since:`2.0.0`
   Set the boot bus conditions. See the `mmc-utils manpage
   <https://manpages.debian.org/unstable/mmc-utils/mmc.1.en.html#bootbus>`_ for
   a description of possible values.

``boot-partitions`` :badge-type:`mapping`
   An eMMC boot partitions mapping. See :ref:`boot-partitions`.

.. _boot-partitions:

eMMC Boot Partitions
....................

eMMC's special boot partitions can be specified using the keyword
``boot-partitions`` containing a mapping of the following options:

``enable`` :badge-type:`integer`
   Enable and select the boot partition. 0 to disable boot partitions.

``boot-ack`` :badge-type:`boolean` :badge-since:`2.0.0`
   Set the boot acknowledge property of the eMMC. The default value is
   ``false``.

``binaries`` :badge-type:`sequence`
   A sequence of binaries to copy to the boot partitions. See :ref:`binaries`.
   This keyword is optional.

.. _binaries:

.. rubric:: Binaries

Binary files are specified by a scalar named ``binaries`` containing a sequence
of mappings with at least an ``input``.

Since :ref:`release-3.0.0`, the written output is always being verified by
reading it back from the device and checking it against the input's SHA256 sum,
including any given offsets. For eMMC boot partitions the read-back verification
is performed on both boot partitions (``boot0`` and ``boot1``). The checksum is
not being verified when ``--skip-checksums`` is given as a runtime argument.
Note, that this checksum is independent from the input's ``sha256sum`` option.
See :ref:`checksum-verification` for details.

``input-offset`` :badge-type:`integer` :badge-type:`string`
   Offset of the input data to be written. This keyword is optional.

``output-offset`` :badge-type:`integer` :badge-type:`string`
   Offset of the written output data. This keyword is optional.

``input`` :badge-type:`mapping`
   An input mapping. See :ref:`input-files`.

MTD Options
-----------

Memory Technology Device (MTD) support is available since: :ref:`release-3.0.0`

MTD Partitions
..............

The section ``partitions`` contains a sequence of mappings describing the
contained partitions of an MTD. Each entry may contain the following options:

``name`` :badge-type:`string` :badge-since:`3.0.0`
   The partition name. The name is used to identify the partition. However,
   multiple partitions may have the same name. The default value is ``null``.

``size`` :badge-type:`integer` :badge-type:`string` :badge-since:`3.0.0`
   The size of the partition. This scalar is mandatory and must be greater than
   zero. The size must also be a multiple of the underlying device's erase block
   size, if not using an expanding partition.

   It is possible set a string with a unit after the size number, e.g. ``12kiB``
   or ``34MB``. Possible units are the same as specified by `GNU parted's unit
   command <https://www.gnu.org/software/parted/manual/parted.html#unit>`_. When
   no unit is specified, the default is sectors.

``offset`` :badge-type:`integer` :badge-type:`string` :badge-since:`3.0.0`
   The offset of a partition, relative to the previous partition (or the
   beginning of the device for the first partition). The default value is ``0``.

``erase`` :badge-type:`boolean` :badge-since:`3.0.0`
   Erases the partition after creation and before writing any data. The default
   value is ``true``. Setting ``erase: false`` is not allowed with ``ubi``,
   because formatting a UBI partition always erases its previous contents.

``expand`` :badge-type:`boolean` :badge-since:`3.0.0`
   Expand a partition to the rest of the device. Only the last partition can be
   expanded. The default is ``false`` for all partitions.

``input`` :badge-type:`mapping` :badge-since:`3.0.0`
   An input mapping. See :ref:`input-files`.

   The written output is always being verified by reading it back from the
   device and checking it against the input's SHA256 sum, including any given
   offsets. The checksum is not being verified when ``--skip-checksums`` is
   given as a runtime argument. Note, that this checksum is independent from the
   input's ``sha256sum`` option. See :ref:`checksum-verification` for details.

``ubi`` :badge-type:`mapping` :badge-since:`5.0.0`
   A mapping with the UBI volumes to create on top of this partition. This
   option is mutually exclusive with ``input``, as a partition either holds raw
   data or UBI volumes. See :ref:`ubi-volumes`.

.. _ubi-volumes:

UBI Volumes
............

UBI (Unsorted Block Images) volume support is available since:
:ref:`release-5.0.0`

Raw NAND flash has no partition table. Instead, the UBI layer manages volumes
inside an MTD. These volumes commonly hold a UBIFS rootfs or raw files for the
bootloader. A partition with an ``ubi`` mapping is formatted with UBI and the
volumes out of its ``volumes`` sequence are created on top of it.

Formatting is always done with ``ubiformat``, which erases all previous content
of the partition and writes fresh erase counters and an empty volume table.

The ``ubi`` mapping contains the following option:

``volumes`` :badge-type:`sequence` :badge-state:`required` :badge-since:`5.0.0`
   A sequence of mappings describing the UBI volumes. Each mapping may contain
   the following options:

   ``name`` :badge-type:`string` :badge-state:`required` :badge-since:`5.0.0`
      The volume name must be non-empty, no longer than 127 bytes, and unique
      within the UBI device. Different UBI devices may reuse the same name.

   ``size`` :badge-type:`integer` :badge-type:`string` :badge-since:`5.0.0`
      The size of a fixed volume must be positive. Omit ``size`` when
      ``expand: true``. The same units as for the partition's ``size`` are
      supported, e.g. ``12kiB`` or ``34MB``. When no unit is specified, the
      default is bytes. UBI rounds the size up to whole logical eraseblocks
      (LEB), so a volume may become slightly larger than specified.

   ``type`` :badge-type:`string` :badge-since:`5.0.0`
      The volume type. Possible options are:

      -  ``dynamic``: Volume that can be used as a UBI character device and can
         hold a UBIFS filesystem. UBI assigns the volume's data to logical
         eraseblocks dynamically.
      -  ``static``: Volume with a fixed amount of logical eraseblocks, meant
         for raw data only. This is what a bootloader usually uses to access
         files directly.

      The default value is ``dynamic``. A static volume cannot be expanded and
      cannot have a filesystem.

   ``filesystem`` :badge-type:`string` :badge-since:`5.0.0`
      The filesystem type of the volume. The only supported filesystem is
      ``ubifs``, which is also the default value of dynamic volumes. Use
      ``null`` to write raw data into the volume. Static volumes have no
      filesystem by default.

      The filesystem is created with ``mkfs.ubifs`` unless the first input is
      a prebuilt ``.ubifs`` image, which supplies the filesystem instead.

   ``mkfs-extra-args`` :badge-type:`string` :badge-since:`5.0.0`
      Extra arguments to be passed to ``mkfs.ubifs``. See ``man mkfs.ubifs``
      for allowed arguments. Free-space fixup (``-F``) is a property of each
      UBIFS filesystem, not of the MTD partition. It does not require reserving
      extra space in the UBI device and is not needed when creating UBIFS on
      the target volume and then copying or extracting files into it.

      These arguments are ignored when the first input is a prebuilt
      ``.ubifs`` image. If the image needs free-space fixup, set ``-F`` when
      building it. The kernel performs the fixup on its first writable mount.

   ``expand`` :badge-type:`boolean` :badge-since:`5.0.0`
      Expand the volume to the rest of the UBI device. If multiple volumes are
      specified to be expanding, then the remaining space is equally divided
      between them. Their sizes are calculated during installation from the
      eraseblocks available on the UBI device. Eraseblocks that cannot be
      divided equally between the expanding volumes stay unused. The default is
      ``false`` for all volumes.

   ``input`` :badge-type:`sequence` :badge-since:`5.0.0`
      A sequence of input mappings. See :ref:`input-files`.

      Volumes with a filesystem get their input files copied into the mounted
      filesystem, or extracted if the basename ends in a recognized archive
      suffix. UBIFS recognizes these archive suffixes regardless of case:
      ``.tar``, ``.tar.gz``, ``.tgz``, ``.tar.bz2``, ``.tbz``, ``.tbz2``,
      ``.tar.xz``, ``.txz``, ``.tar.zst``, ``.tzst``, ``.tar.lz``,
      ``.tar.lzma``, ``.tlz``, ``.tar.lzo``, ``.tar.Z``, and ``.taz``.

      A basename ending in lowercase ``.ubifs`` is written directly to the
      volume. The filesystem is then mounted writable so that UBIFS can
      resize the filesystem. A prebuilt ``.ubifs`` image must be the first
      input if present. Ordinary files and archives can follow it.

      Volumes without a filesystem accept at most one input file. It is
      written directly with ``ubiupdatevol``, which replaces the entire volume's
      contents.

      Raw volume writes are always being verified by reading the volume back
      and checking it against the input's SHA256 sum. The checksum is not
      being verified when ``--skip-checksums`` is given as a runtime
      argument. Note, that this checksum is independent from the input's
      ``sha256sum`` option. See :ref:`checksum-verification` for details.

.. _input-files:

Input Files
-----------

Input files are specified by a scalar named ``input`` containing a mapping with
at least a ``filename``. For verifying the checksum of the given input file by
``filename``, an optional checksum can be provided with ``md5sum`` and/or
``sha256sum``. These sums are verified before writing. Note that the automatic
SHA256 read-back verification of the written data is only performed for raw and
binary writes, not for input files copied into a filesystem, archives extracted
into a filesystem, or raw ext[234] filesystem images. See
:ref:`checksum-verification` for a complete description of both mechanisms.

``filename`` :badge-type:`string`
   A valid relativ path pointing to a file that should be written to the parent
   partition or volume.

``md5sum`` :badge-type:`string`
   The MD5 sum of the given file specified by ``filename``. This sum is computed
   over the input file and checked against the provided value before writing to
   the target partition or volume. This check is skipped when
   ``--skip-checksums`` is given as a runtime argument. See
   :ref:`checksum-verification` for details.

``sha256sum`` :badge-type:`string`
   The SHA256 sum of the given file specified by ``filename``. This sum is
   computed over the input file and checked against the provided value before
   writing to the target partition or volume. This check is skipped when
   ``--skip-checksums`` is given as a runtime argument. See
   :ref:`checksum-verification` for details.

.. _supported-file-types:

Supported File Types
....................

The provided input files are copied to the filesystem of the corresponding
partition by default. However, if files are of one of the supported special file
types, they are treated as following.

``tar`` or ``tar.*``
   Archives and compressed archives are extracted into the filesystem.

``ext[234]``
   Raw filesystem files are written directly to the partition. This overrides
   any existing filesystem, so it should be specified as ``filesystem: null`` or
   not be specified at all. Additionally ext filesystems are resized to utilize
   the whole partition.

``ubifs``
   Raw filesystem images are written directly to the UBI volume. This overrides
   any existing filesystem. Additionally, the UBIFS filesystem is mounted after
   writing, so that it resizes itself to utilize the whole volume. Only works on
   :ref:`ubi-volumes`.
