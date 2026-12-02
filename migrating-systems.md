# Migrating Systems

*Software Kernthemen* — 18 November, 2026

| | |
| --- | --- |
| Status | IN PROGRESS |
| Reviewed | NOT REVIEWED |
| Main Authors | Martin Schwan |

> **Norms and Best Practices**
>
> The key words "MUST", "MUST NOT", "REQUIRED", "SHALL", "SHALL NOT",
> "SHOULD", "SHOULD NOT", "RECOMMENDED", "MAY", and "OPTIONAL" in this
> document are to be interpreted as described in [RFC 2119][rfc2119].

## Table of Contents

1. [Overview and Ideas](#1-overview-and-ideas)
2. [Use Cases](#2-use-cases)
3. [Scenarios](#3-scenarios)
4. [Implementation](#4-implementation)
   - [4.1 Layout Configuration](#41-layout-configuration)
   - [4.2 Internals](#42-internals)

## 1 Overview and Ideas

Migrating an old system to a new one with a different layout, but we want to
retain certain data, like configuration files.

```sh
# Migrate mmcblk2 to new layout contained in new-layout.partup
partup migrate new-layout.partup /dev/mmcblk2
```

Configuration layout in partup package contains description as usual.

- Partitions not containing any input data, will be copied from the old system.
- Partitions in the new system must be at least as big as the old one. An
  exception are new partitions not included in the old system.

Allow for individual files to be copied over? E.g. configuration file in the
rootfs, that are needed in the new one.

How copying works internally:

- Make an image file from the partition and save it locally.
- Save any individually required files locally (maybe in subdirectory named
  like the partition).
- Write the image file to the new partition with the same name.
- Write any individual files to the new partition.

## 2 Use Cases

Customer wants to use the new partition layout including the "config"
partition. The old system was a simple A/B layout with no additional
partitions. But the customer does not want to lose existing data of their
devices. This is especially important for devices already deployed in the
field.

## 3 Scenarios

There exist different scenarios where information is transferred over from the
old system to the new one:

1. Change the disklabel (e.g. msdos to gpt)
2. Create new partition without any reference/dependency to the old system
3. Copy files and/or directories from arbitrary old partition to any new
   partition
4. Copy complete old partition contents to new partition at different
   place/name/offset
5. Transferring bootloaders at raw offsets (is this really relevant? One could
   just write the new bootloader and be done with it)
6. Transferring bootloader environments (this may be risky to do, as the old
   environment may be incompatible to the new bootloader; but I suspect this is
   probably fine in most cases)

Another possible scenario could be:

- Creating and/or manipulating files on a new partition with a script

## 4 Implementation

### 4.1 Layout Configuration

New `migrate` section with `from` and `to` objects:

```yaml
api-version: 3
disklabel: msdos

raw:
  - input-offset: 0
    output-offset: 32kiB
    input:
      filename: u-boot.bin

migrate:
  # copy file with relative path
  - from:
      partition: boot
      path: bootenv.txt
    to:
      partition: boot
      path: bootenv.txt
  # copy file with absolute path and numbered (unnamed) partitions
  - from:
      partition: 2
      path: /root/.bashrc
    to:
      partition: 2
      path: /root/.bashrc
  # copy directory
  - from:
      partition: root
      path: /etc/rauc-hawkbit-updater/
  - to:                              # see note [1]
      partition: config
      path: rauc-hawkbit-updater/
  # copy complete partition
  - from:
      partition: 1
    to:
      partition: 4
  # copy raw data
  - from:
      offset: 32kiB
      size: 1MiB
  - to:                              # see note [1]
      offset: 32kiB
  # execute script
  - from:
      partition: config
      script: custom-script.sh
    to:
      partition: config

partitions:
  - type: primary
    filesystem: fat32
    size: 128MiB
    offset: 4MiB
    input:
      - filename: Image
      - filename: oftree
      - filename: bootenv.txt

  - type: primary
    filesystem: ext4
    expand: true
    input:
      - filename: rootfs.tar.gz
```

Note [1]: in the original document the `to` of the "copy directory" and "copy
raw data" examples is rendered as its own list item (a `-` at the same
indentation as `from`). Reproduced here verbatim; it most likely intends a
single entry with both a `from` and a `to` object, as in the other examples.

The disklabel does not need migration, as the new disklabel simply overwrites
the old one. The old disklabel does not need to be preserved, as it does not
contain valuable information.

The `migrate` section shall be executed last. First, the partition and `raw`
input must be written. Then, the individual files specified in `migrate` are
copied over.

The `partition` section is mandatory. A partition may contain an optional
`input`. It is explicitly allowed to copy the complete content of an old
partition to the new (empty) one. The new partition must specify a
`filesystem`, if it is left empty.

Paths in `filename` in items in the `migrate` section are always relative to
the partition, whether they are specified as an absolute or relative path.

A shell script can be executed by specifying the used script with `script` in
`from`. This can only be used in conjunction with `partition` in the `from` and
`to` object. The script must be included with the partup package and is
executed from there. The values set with `partition` are passed to the script
via environment variables, so the script has better information on which source
and destination partition to migrate from and to. Beware, that the script may
execute arbitrary code on the system partup migrate is run on.

### 4.2 Internals

TODO: Where do we allocate space for transferring files? In a tmpfs? E.g.
`/run/partup/...` should be located in a tmpfs

TODO: Can we compress the files by storing them temporarily in a squashfs?
Maybe place the squashfs in the aforementioned tmpfs location

---

*Converted from `migrating-systems.pdf` (v5-20261118_131204).*

[rfc2119]: https://datatracker.ietf.org/doc/html/rfc2119
