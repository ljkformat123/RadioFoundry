# YSF conventional channels in the codeplug

<!-- SPDX-License-Identifier: MIT -->

A YSF channel is a channel record whose kind is 5 plus a channel tag (10) that carries the mode's parameter block and,
as a mode-scoped record (10.5), the radio-wide identity. The record itself is the safe stand-in the tag rules give every
mode: DMR, receive only (channel-modes.md 2.3). Frequencies, name, tones, power and the flags the plain channel has
stay in the record, as for the other modes.

## 1. The channel tag's parameter block, 13 octets

| Offset | Size | Field |
|---|---|---|
| 0 | 1 | Data type, bits 0-1 (`YSF_DT_*`: 0 VD mode 1, 1 data FR, 2 VD mode 2, 3 voice FR) and Narrow deviation, bit 2 (clear: wide) |
| 1 | 1 | RX DG-ID, 0-127; 0 receives every DG-ID |
| 2 | 1 | TX DG-ID: bit 7 set holds the value in bits 0-6, clear follows the RX DG-ID |
| 3 | 10 | Destination call sign, printable ASCII, spaces after its end; all spaces reads as `ALL` |

## 2. The radio-wide identity record, 30 octets

Three call signs of 10 octets each: the own (source) call sign, the downlink and the uplink. Printable ASCII, spaces
after the end of each; an empty field reads as blank. A field left empty writes spaces. The record belongs to kind 5
(channel-modes.md 5): `MODE_KEY.setting + 5`.

## 3. What the radio does with them

`core/ysf/ysf_codeplug.c` reads and writes both blocks (`ysf_conv_load`, `ysf_conv_save`); `core/radio/radio_ysf.c`
takes the block's fields as the channel's settings and the identity's own call sign as the source of its transmissions,
falling back to the radio-wide settings for a channel without a block. The editor's module is
`site/static/js/codeplug/mode_ysf.js`.
