#include "migrate.hpp"

#include "circuit_file_io.hpp"

#include <cctype>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace cl {

namespace {

// -- handler 1: gate renames -------------------------------------------------
// Gate types removed or replaced between legacy versions. A null `note` means a
// silent alias (no behavioral change); a non-null note is a behavior change the
// user should see. This table replaces the legacy loader's if-ladder of
// wxMessageBox calls — add a row to migrate a newly-removed gate.
struct Rename {
	const char *from;
	const char *to;
	const char *note;
};

const Rename kRenames[] = {
	{ "AM_RAM_16x16_Single_Port", "AM_RAM_16x16", nullptr },
	{ "AA_DFF", "AE_DFF_LOW",
	  "The high-active-reset D flip-flop was removed; replaced with the low-active-reset version." },
	{ "BA_JKFF", "BE_JKFF_LOW",
	  "The high-active-reset JK flip-flop was removed; replaced with the low-active-reset version." },
	{ "BA_JKFF_NT", "BE_JKFF_LOW_NT",
	  "The high-active-reset negative-edge JK flip-flop was removed; replaced with the low-active-reset version." },
};

void applyRenames(CircuitFile &cf, std::vector<MigrationNotice> &out) {
	for (Page &pg : cf.pages)
		for (GateInstance &g : pg.gates)
			for (const Rename &r : kRenames) {
				if (g.libName != r.from) continue;
				std::string oldName = g.libName;
				g.libName = r.to;
				MigrationNotice n;
				n.gateUuid = g.uuid;
				n.libName = g.libName;
				n.autoFixed = true;
				if (r.note) {
					n.severity = Severity::Warning;
					n.summary = oldName + " is deprecated, replaced with " + r.to;
					n.detail = r.note;
				} else {
					n.severity = Severity::Info;
					n.summary = oldName + " renamed to " + r.to;
				}
				out.push_back(std::move(n));
				break;
			}
}

// -- handler 2: decoder output-width fix -------------------------------------
// The DECODER gate historically sized its output bus as ceil(pow(inBits, 2)) —
// inBits squared — instead of 2^inBits. For inBits 2 and 4 the two agree, but a
// 3-bit decoder had 9 outputs (OUT_0..OUT_8) where it should have 8. The core now
// declares the correct count; this handler only speaks up when that actually
// costs a saved circuit something — a wire attached to a dropped output. When
// nothing was wired to the vanished pins it stays silent (real files carry many
// such decoders, and a notice per gate would just be noise).

bool isDecoder(const std::string &libName) {
	std::string lower = libName;
	for (char &c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
	return lower.find("decoder") != std::string::npos;
}

// The index n of an "OUT_n" pin, or -1 if the pin is not an output.
int outIndex(const std::string &pin) {
	if (pin.rfind("OUT_", 0) != 0) return -1;
	try {
		return std::stoi(pin.substr(4));
	} catch (...) {
		return -1;
	}
}

void applyDecoderWidth(CircuitFile &cf, std::vector<MigrationNotice> &out) {
	for (Page &pg : cf.pages) {
		for (GateInstance &g : pg.gates) {
			if (!isDecoder(g.libName)) continue;

			int inBits = -1;
			for (const Param &p : g.params)
				if (p.name == "INPUT_BITS") {
					try {
						inBits = std::stoi(p.value);
					} catch (...) {
					}
				}
			// The upper bound keeps `1 << inBits` defined. It is far past anything
			// buildable -- a 30-bit decoder would want a billion outputs -- so a
			// value above it is a corrupt or hostile file, not a wide decoder.
			if (inBits <= 0 || inBits > 30) continue;

			int buggy = inBits * inBits; // old: ceil(pow(inBits, 2))
			int fixed = 1 << inBits;     // new: 2^inBits
			if (fixed >= buggy) continue; // the fix only adds/keeps outputs — safe

			// Outputs OUT_[fixed .. buggy-1] disappear; collect any that are wired.
			std::vector<int> dropped;
			for (const WireInstance &w : pg.wires)
				for (const WireSegment &s : w.segments)
					for (const WireConn &c : s.connects) {
						if (c.gateUuid != g.uuid) continue;
						int idx = outIndex(c.pin);
						if (idx >= fixed && idx < buggy) dropped.push_back(idx);
					}
			if (dropped.empty()) continue; // corrected silently — nothing was lost

			std::string pins;
			for (size_t i = 0; i < dropped.size(); ++i) {
				if (i) pins += ", ";
				pins += "OUT_" + std::to_string(dropped[i]);
			}
			MigrationNotice n;
			n.gateUuid = g.uuid;
			n.libName = g.libName;
			n.severity = Severity::Warning;
			n.autoFixed = false;
			n.summary = "Decoder loses wired output(s): " + pins;
			n.detail = "This decoder had " + std::to_string(buggy) +
			           " outputs due to a width bug; the corrected count is " +
			           std::to_string(fixed) + ". Wire(s) attached to " + pins +
			           " will be disconnected. Reconnect them to a valid output (OUT_0.." +
			           std::to_string(fixed - 1) + ") after loading.";
			out.push_back(std::move(n));
		}
	}
}

// -- text encoding ---------------------------------------------------------------
// Windows builds stored labels as Windows-1252 bytes; everything that reads them
// now expects UTF-8, so bytes that are not valid UTF-8 are taken to be 1252.

bool isValidUtf8(const std::string &s) {
	for (size_t i = 0; i < s.size();) {
		const unsigned char c = (unsigned char)s[i];
		size_t len;
		unsigned cp;
		if (c < 0x80) { i++; continue; }
		else if (c >= 0xC2 && c <= 0xDF) { len = 2; cp = c & 0x1F; }
		else if (c >= 0xE0 && c <= 0xEF) { len = 3; cp = c & 0x0F; }
		else if (c >= 0xF0 && c <= 0xF4) { len = 4; cp = c & 0x07; }
		else return false;
		if (i + len > s.size()) return false;
		for (size_t k = 1; k < len; k++) {
			const unsigned char cc = (unsigned char)s[i + k];
			if ((cc & 0xC0) != 0x80) return false;
			cp = (cp << 6) | (cc & 0x3F);
		}
		// Overlong forms, UTF-16 surrogates, and anything past U+10FFFF.
		if ((len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) ||
		    (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF)
			return false;
		i += len;
	}
	return true;
}

// 0x80-0x9F, where 1252 differs from Latin-1. Its five unassigned bytes keep their
// own code points, as Windows' own conversion does.
const unsigned short kCp1252High[32] = {
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
	0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
	0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
	0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

std::string cp1252ToUtf8(const std::string &s) {
	std::string out;
	out.reserve(s.size() * 2);
	for (unsigned char c : s) {
		const unsigned cp = (c >= 0x80 && c <= 0x9F) ? kCp1252High[c - 0x80] : c;
		if (cp < 0x80) {
			out += (char)cp;
		} else if (cp < 0x800) {
			out += (char)(0xC0 | (cp >> 6));
			out += (char)(0x80 | (cp & 0x3F));
		} else {
			out += (char)(0xE0 | (cp >> 12));
			out += (char)(0x80 | ((cp >> 6) & 0x3F));
			out += (char)(0x80 | (cp & 0x3F));
		}
	}
	return out;
}

void repairLegacyText(CircuitFile &cf) {
	for (Page &page : cf.pages)
		for (GateInstance &g : page.gates)
			for (Param &p : g.params)
				if (!isValidUtf8(p.value)) p.value = cp1252ToUtf8(p.value);
}

using Handler = void (*)(CircuitFile &, std::vector<MigrationNotice> &);

const Handler kHandlers[] = { applyRenames, applyDecoderWidth };

} // namespace

std::vector<MigrationNotice> migrate(CircuitFile &cf) {
	std::vector<MigrationNotice> notices;
	for (Handler h : kHandlers) h(cf, notices);
	return notices;
}

bool isNewerMajor(const std::string &fileVersion, const std::string &current) {
	return std::strtol(fileVersion.c_str(), nullptr, 10) > std::strtol(current.c_str(), nullptr, 10);
}

bool isFromNewerVersion(const std::string &text, const std::string &appVersion) {
	try {
		if (detectFormat(text) == SourceFormat::SexprV3) return readFormatVersion(text) > kFormatVersion;
		return isNewerMajor(legacyVersion(text), appVersion);
	} catch (...) {
		// Never throws: an unreadable file is loadCircuit's to report.
		return false;
	}
}

LoadResult loadCircuit(const std::string &text) {
	LoadResult r;
	r.source = detectFormat(text);
	// The readers start at the first real byte, so a byte order mark never
	// reaches them. Detection already looked past it.
	const std::string body = text.substr(bomLength(text));
	switch (r.source) {
	case SourceFormat::SexprV3:
		r.file = readCircuitFile(body); // already the target format; no migration
		break;
	case SourceFormat::XmlV1:
	case SourceFormat::XmlV2:
		r.file = readLegacyCdl(body);
		r.notices = migrate(r.file);
		break;
	default:
		throw std::runtime_error("loadCircuit: unrecognized .cdl format");
	}
	// v3 files too: Windows builds have written them with 1252 labels as well.
	repairLegacyText(r.file);
	return r;
}

} // namespace cl
