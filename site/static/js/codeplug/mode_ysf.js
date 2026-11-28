// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The YSF mode module of the Codeplug Editor (docs/spec/ysf-codeplug.md): kind 5 (conventional) on the channel-mode
// layer (channelmodes.js). Bytes to fields and back, and the fields the pages show, as data. A YSF channel's talk
// target is a destination call sign held in its own block, not a contact.

import { u8, grow } from "./modebytes.js";

export const DGID_MAX = 127;		// 0: every DG-ID on receive, none on transmit
export const TX_SET = 0x80;		// a stored TX DG-ID holds a value (clear: the RX DG-ID)
export const DEST_ALL = "ALL";		// the destination an all-spaces field reads as, and is written as
export const CALLSIGN_LEN = 10;
export const DT_MASK = 0x03, NARROW = 0x04;

// A call sign as the block holds it: printable ASCII, the rest spaces; trailing spaces read off
export function unpackCallsign(b, o = 0) {
	let s = "";
	for (let i = 0; i < CALLSIGN_LEN; i++) {
		const c = u8(b, o + i);
		s += c >= 0x20 && c <= 0x7E ? String.fromCharCode(c) : " ";
	}
	return s.replace(/ +$/, "");
}

export function packCallsign(s, b, o = 0) {
	const t = String(s ?? "").slice(0, CALLSIGN_LEN);
	for (let i = 0; i < CALLSIGN_LEN; i++) {
		const c = i < t.length ? t.charCodeAt(i) : 0x20;
		b[o + i] = c >= 0x20 && c <= 0x7E ? c : 0x20;
	}
}

// --- Conventional channel (5) ---

export function decodeConv(b) {
	const f = u8(b, 0);
	let rx = u8(b, 1);
	if (rx > DGID_MAX) rx = 0;
	const t = u8(b, 2);
	const dest = unpackCallsign(b, 3);
	return {
		dt: f & DT_MASK,
		narrow: (f & NARROW) !== 0,
		rxDgid: rx,
		txDgid: (t & TX_SET) !== 0 ? t & DGID_MAX : rx,
		dest: dest === "" ? DEST_ALL : dest,
	};
}

export function encodeConv(p, prev = null) {
	const v = grow(prev, 3 + CALLSIGN_LEN);
	const rx = p.rxDgid >= 0 && p.rxDgid <= DGID_MAX ? p.rxDgid : 0;
	v[0] = (v[0] & ~(DT_MASK | NARROW)) | (p.dt & DT_MASK) | (p.narrow ? NARROW : 0);
	v[1] = rx;
	v[2] = p.txDgid === rx ? 0 : TX_SET | (p.txDgid & DGID_MAX);
	packCallsign(p.dest === "" ? DEST_ALL : p.dest, v, 3);
	return v;
}

// --- The radio-wide identity block (30): own, down and up call signs ---

export function decodeIdentity(b) {
	return {
		src: unpackCallsign(b, 0),
		down: unpackCallsign(b, CALLSIGN_LEN),
		up: unpackCallsign(b, 2 * CALLSIGN_LEN),
	};
}

export function encodeIdentity(s, prev = null) {
	const v = grow(prev, 3 * CALLSIGN_LEN);
	packCallsign(s.src ?? "", v, 0);
	packCallsign(s.down ?? "", v, CALLSIGN_LEN);
	packCallsign(s.up ?? "", v, 2 * CALLSIGN_LEN);
	return v;
}

const callField = (key, label, help) => ({ key, label, type: "text", help });

export const ysfKind = {
	id: 5,
	feature: "YSF",
	systemType: null,
	contacts: false,
	ownFreqs: true,
	defaultTx: true,
	recordFields: [],
	flags: {},
	newParams: () => ({ dt: 2, narrow: false, rxDgid: 0, txDgid: 0, dest: DEST_ALL }),
	decode: decodeConv,
	encode: encodeConv,
	fields: () => [
		{ key: "dt", label: "editor.ysf.dt", type: "select", options: () => [
			[0, "editor.ysf.dt_vd1"], [1, "editor.ysf.dt_data"], [2, "editor.ysf.dt_vd2"], [3, "editor.ysf.dt_voice"],
		] },
		{ key: "narrow", label: "editor.ysf.narrow", type: "bool", help: "editor.ysf.narrow_help" },
		{ key: "rxDgid", label: "editor.ysf.rx_dgid", type: "int", min: 0, max: DGID_MAX, help: "editor.ysf.dgid_any" },
		{ key: "txDgid", label: "editor.ysf.tx_dgid", type: "int", min: 0, max: DGID_MAX, blank: (p) => p.rxDgid },
		callField("dest", "editor.ysf.dest", "editor.ysf.dest_help"),
	],
	validate(c, p, problem) {
		const dest = String(p?.dest ?? "");
		if (dest.length > CALLSIGN_LEN) problem.warn("dest", "ysf_dest_long", { max: CALLSIGN_LEN });
		else if (/[^\x20-\x7E]/.test(dest)) problem.err("dest", "ysf_dest_chars");
	},
	settings: {
		key: "ysf",
		decode: decodeIdentity,
		encode: (s, prev) => (s.src === "" && s.down === "" && s.up === "" ? null : encodeIdentity(s, prev)),
		fields: [
			callField("src", "editor.ysf.src", "editor.ysf.src_help"),
			callField("down", "editor.ysf.down", "editor.ysf.down_help"),
			callField("up", "editor.ysf.up", "editor.ysf.up_help"),
		],
		validate() {},
	},
};
