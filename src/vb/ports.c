/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */
#include "vb/parts.h"

// The registers at 02000000: the link port, the pad's port, the timer and the wait controller

enum {
	CCR = 0x00, CCSR = 0x04, CDTR = 0x08, CDRR = 0x0C, SDLR = 0x10, SDHR = 0x14,
	TLR = 0x18, THR = 0x1C, TCR = 0x20, WCR = 0x24, SCR = 0x28,

	TICK = 400,             // 20 us
	PAD_READ = 10240,       // 16 buttons at 31.25 kHz
	LINK_BYTE = 3200,       // 8 bits at 50 kHz
	LINK_LOOK = 400,        // how often to look at the cable

	TCR_ENABLE = 0x01, TCR_CLEAR = 0x04, TCR_INTERRUPT = 0x08, TCR_FAST = 0x10,
	SCR_ABORT = 0x01, SCR_HARDWARE = 0x04, SCR_CLOCK = 0x10, SCR_LATCH = 0x20, SCR_INHIBIT = 0x80,
	CCR_START = 0x04, CCR_EXTERNAL = 0x10, CCR_INHIBIT = 0x80,
	CCSR_WRITE = 0x02, CCSR_SIGNAL = 0x08, CCSR_LEVEL = 0x10, CCSR_INHIBIT = 0x80, CCSR_SAMPLE = 0x04,
};

void portsReset(struct Vb* vb) {
	struct VbPorts* const p = &vb->s.ports;
	memset(p, 0, sizeof *p);
	p->tickAt = TICK;
	p->padAt = p->linkAt = VB_NEVER;
	p->counter = 0xFFFF;
	p->ccsr = CCSR_WRITE | CCSR_SIGNAL | CCSR_LEVEL | CCSR_INHIBIT | CCSR_SAMPLE;
	p->farLines = CCSR_WRITE | CCSR_SIGNAL;
	p->lookAt = vb->cable ? LINK_LOOK : VB_NEVER;
}

// The timer's counter came to 0 from something else
static void timerZero(struct VbPorts* p) {
	if (p->tcr & TCR_INTERRUPT) {
		p->timerLine = true;
	}
}

static void timerCount(struct VbPorts* p) {
	if (!p->counter) {
		p->counter = p->reload;
	} else if (!--p->counter) {
		timerZero(p);
	}
	p->zero |= !p->counter;
}

static void timerReload(struct VbPorts* p, uint16_t reload, int32_t now) {
	bool const was = p->counter;
	p->reload = p->counter = reload;
	p->tick = 0;
	p->tickAt = now + TICK;
	if (was && !reload) {
		timerZero(p);
	}
	p->zero |= !reload && (p->tcr & TCR_ENABLE);
}

static void timerControl(struct VbPorts* p, uint8_t v) {
	bool const was = p->tcr & TCR_ENABLE, on = v & TCR_ENABLE;
	bool const faster = (v & TCR_FAST) && !(p->tcr & TCR_FAST);
	if (!(v & TCR_INTERRUPT)) {
		p->timerLine = false;
	}
	// Turning the timer off in the same write keeps the zero
	if ((v & TCR_CLEAR) && !(was && !on) && (p->counter || !was)) {
		p->zero = p->timerLine = false;
	}
	p->tcr = v & (TCR_ENABLE | TCR_INTERRUPT | TCR_FAST);
	if (on && faster && p->tick) {
		timerCount(p);
	}
	p->zero |= on && !p->counter;
}

static void padDone(struct VbPorts* p, uint16_t pad) {
	p->sdr = pad;
	p->padAt = VB_NEVER;
	// The pad's signature, always 1, keeps this from ever happening
	if (!(p->scr & SCR_INHIBIT) && (pad & 0xFFF0) && !(pad & 0x000E)) {
		p->padLine = true;
	}
}

static void padControl(struct VbPorts* p, uint8_t v, uint16_t pad, int32_t now) {
	if (v & SCR_INHIBIT) {
		p->padLine = false;
	}
	if (v & SCR_LATCH) {
		p->shift = pad;
		p->shifted = 0;
	} else if ((p->scr & SCR_CLOCK) && !(v & SCR_CLOCK) && p->shifted < 16) {
		// The pad gets the opposite of what's written: its clock rises here. The last button comes with
		// the 16th
		p->sdr = (uint16_t) (p->shift >> (15 - p->shifted));
		p->shifted++;
	}
	p->scr = v & (SCR_ABORT | SCR_CLOCK | SCR_LATCH | SCR_INHIBIT);
	if (v & SCR_ABORT) {
		p->padAt = VB_NEVER;
	} else if ((v & SCR_HARDWARE) && p->padAt == VB_NEVER) {
		p->padAt = now + PAD_READ;
	}
}

// The link port. The console with the clock sends its byte as it starts, and one that waits for a clock answers with its own,
// which is there by the last bit: each has the other's when the transfer ends, at the same time. A cable is looked at
// often enough for that: what's sent is there VB_CABLE_AHEAD later, and seen by LINK_LOOK after that.

static uint64_t linkTick(const struct VbPorts* p, int32_t clock) {
	return (uint64_t) p->frames * VB_FRAME + (uint64_t) clock;
}

static void linkSend(struct Vb* vb, int32_t now, uint64_t arrive, unsigned kind, uint8_t value) {
	struct ArqCableEvent const e = { arrive, (uint8_t) kind, value, 0 };
	vb->cable->send(vb->cable->context, linkTick(&vb->s.ports, now), &e);
}

static void linkLook(struct Vb* vb, int32_t now) {
	struct VbPorts* const p = &vb->s.ports;
	struct ArqCableEvent e;
	vb->cable->progress(vb->cable->context, linkTick(p, now));
	while (vb->cable->receive(vb->cable->context, linkTick(p, now), true, &e)) {
		if (e.kind == ARQ_CABLE_LINE) {
			p->farLines = e.value & (CCSR_WRITE | CCSR_SIGNAL);
		} else if (e.kind == ARQ_CABLE_OWN) {
			p->farByte = e.value;
			p->farCame = true;
		} else if (p->linkWaits) {
			uint64_t const done = e.arrive - VB_CABLE_AHEAD + LINK_BYTE, frame = linkTick(p, 0);
			p->linkWaits = false;
			p->farByte = e.value;
			p->farCame = true;
			p->linkAt = done > linkTick(p, now) && done - frame < 2 * VB_FRAME ? (int32_t) (done - frame) : now + 1;
			linkSend(vb, now, done, ARQ_CABLE_OWN, p->sending);
		}
	}
}

// With no other console, its bits read as 0 (they're undefined) and its lines are like this one's
static void linkDone(struct Vb* vb) {
	struct VbPorts* const p = &vb->s.ports;
	if (vb->cable) {
		linkLook(vb, p->linkAt);
	} else {
		rumbleByte(&vb->s.rumble, p->sending);
	}
	p->linkAt = VB_NEVER;
	p->cdrr = p->farCame ? p->farByte : 0;
	p->farCame = false;
	if (!(p->ccr & CCR_INHIBIT)) {
		p->linkLine = true;
	}
	uint8_t const lines = p->ccsr & (vb->cable ? p->farLines : 0xFF);
	bool const signal = (lines & CCSR_SIGNAL) && (lines & CCSR_WRITE);
	p->ccsr = (uint8_t) ((p->ccsr & ~CCSR_SAMPLE) | (signal ? CCSR_SAMPLE : 0));
	if (!(p->ccsr & CCSR_INHIBIT) && signal == !!(p->ccsr & CCSR_LEVEL)) {
		p->signalLine = true;
	}
}

static void linkControl(struct Vb* vb, uint8_t v, int32_t now) {
	struct VbPorts* const p = &vb->s.ports;
	if (v & CCR_INHIBIT) {
		p->linkLine = false;
	}
	p->ccr = v & (CCR_INHIBIT | CCR_EXTERNAL);
	if ((v & CCR_START) && p->linkAt == VB_NEVER && !p->linkWaits) {
		p->linkWaits = true;
		p->farCame = false;
		p->sending = p->cdtr;
	}
	if (p->linkWaits && !(v & CCR_EXTERNAL)) {
		p->linkWaits = false;
		p->linkAt = now + LINK_BYTE;
		if (vb->cable) {
			linkSend(vb, now, linkTick(p, now) + VB_CABLE_AHEAD, ARQ_CABLE_BYTE, p->sending);
		}
	}
}

void vbSetCable(struct Vb* vb, const struct ArqCable* cable) {
	vb->cable = cable;
	vb->s.ports.farLines = CCSR_WRITE | CCSR_SIGNAL;
	vb->s.ports.lookAt = cable ? vb->s.cpu.clock : VB_NEVER;
	if (vb->rom) {
		vbLines(vb);
	}
}

// The timer's ticks up to a time
static void timerRun(struct VbPorts* p, int32_t now) {
	while (p->tickAt <= now) {
		p->tickAt += TICK;
		p->tick = p->tick == 4 ? 0 : p->tick + 1;
		if ((p->tcr & TCR_ENABLE) && ((p->tcr & TCR_FAST) || !p->tick)) {
			timerCount(p);
		}
	}
}

uint32_t portsRead(struct Vb* vb, uint32_t a) {
	struct VbPorts* const p = &vb->s.ports;
	if ((a & 0x3F) == TLR || (a & 0x3F) == THR || (a & 0x3F) == TCR) {
		timerRun(p, vb->s.cpu.clock);
		vb->wait.stored = true; // it changes with nothing due
	}
	switch (a & 0x3F) {
	case CCR: return 0x6D | p->ccr | (p->linkWaits || p->linkAt != VB_NEVER ? 2 : 0);
	case CCSR: return 0x60 | p->ccsr | (p->ccsr & (vb->cable ? p->farLines : 0xFF) & CCSR_WRITE ? 1 : 0);
	case CDTR: return p->cdtr;
	case CDRR: return p->cdrr;
	case SDLR: return p->sdr & 0xFF;
	case SDHR: return p->sdr >> 8;
	case TLR: return p->counter & 0xFF;
	case THR: return p->counter >> 8;
	case TCR: return 0xE0 | TCR_CLEAR | p->tcr | (p->zero ? 2 : 0);
	case WCR: return 0xFC | p->wcr;
	case SCR: return 0x4C | p->scr | (p->padAt != VB_NEVER ? 2 : 0);
	default: return 0;
	}
}

void portsWrite(struct Vb* vb, uint32_t a, uint8_t v) {
	struct VbPorts* const p = &vb->s.ports;
	int32_t const now = vb->s.cpu.clock;
	portsRun(vb, now); // the ticks while the timer was off
	switch (a & 0x3F) {
	case CCR: linkControl(vb, v, now); break;
	case CCSR:
		if (v & CCSR_INHIBIT) {
			p->signalLine = false;
		}
		p->ccsr = (uint8_t) ((p->ccsr & CCSR_SAMPLE) | (v & (CCSR_INHIBIT | CCSR_LEVEL | CCSR_SIGNAL | CCSR_WRITE)));
		if (vb->cable) {
			linkSend(vb, now, linkTick(p, now) + VB_CABLE_AHEAD, ARQ_CABLE_LINE, p->ccsr & (CCSR_SIGNAL | CCSR_WRITE));
		}
		break;
	case CDTR: p->cdtr = v; break;
	case TLR: timerReload(p, (uint16_t) ((p->reload & 0xFF00) | v), now); break;
	case THR: timerReload(p, (uint16_t) ((p->reload & 0xFF) | v << 8), now); break;
	case TCR: timerControl(p, v); break;
	case WCR: p->wcr = v & 3; break;
	case SCR: padControl(p, v, vb->s.pad, now); break;
	default: return;
	}
	vbLines(vb);
}

void portsRun(struct Vb* vb, int32_t now) {
	struct VbPorts* const p = &vb->s.ports;
	timerRun(p, now);
	if (p->padAt <= now) {
		padDone(p, vb->s.pad);
	}
	while (p->linkAt <= now || p->lookAt <= now) {
		if (p->linkAt <= p->lookAt) {
			linkDone(vb);
		} else {
			linkLook(vb, p->lookAt);
			p->lookAt += LINK_LOOK;
		}
	}
}

// When the counter next comes to 0, if that asks for an interrupt. Its other ticks are only counted, when the program
// looks and at the end of a frame at the latest.
static int32_t timerNext(const struct VbPorts* p) {
	if (!(p->tcr & TCR_ENABLE) || !(p->tcr & TCR_INTERRUPT) || !(p->counter | p->reload)) {
		return VB_NEVER;
	}
	int32_t const counts = p->counter ? p->counter : p->reload + 1;
	int32_t const ticks = p->tcr & TCR_FAST ? counts : counts * 5 - p->tick;
	return p->tickAt + (ticks - 1) * TICK;
}

int32_t portsNext(const struct Vb* vb) {
	const struct VbPorts* const p = &vb->s.ports;
	int32_t next = timerNext(p);
	next = p->padAt < next ? p->padAt : next;
	next = p->linkAt < next ? p->linkAt : next;
	return p->lookAt < next ? p->lookAt : next;
}

void portsFrame(struct Vb* vb) {
	struct VbPorts* const p = &vb->s.ports;
	lessFrame(&p->tickAt);
	lessFrame(&p->padAt);
	lessFrame(&p->linkAt);
	lessFrame(&p->lookAt);
	p->frames++;
	rumbleFrame(&vb->s.rumble);
}

void portsLoaded(struct Vb* vb) {
	struct VbPorts* const p = &vb->s.ports;
	timeLoaded(&p->tickAt, TICK);
	timeLoaded(&p->padAt, PAD_READ);
	timeLoaded(&p->linkAt, LINK_BYTE);
	timeLoaded(&p->lookAt, LINK_LOOK);
	p->lookAt = !vb->cable ? VB_NEVER : p->lookAt == VB_NEVER ? 0 : p->lookAt;
	p->farLines &= CCSR_WRITE | CCSR_SIGNAL;
	boolLoaded(&p->farCame);
	rumbleLoaded(&vb->s.rumble);
	p->tickAt = p->tickAt == VB_NEVER ? VB_FRAME : p->tickAt;
	p->tick %= 5;
	p->shifted = p->shifted > 16 ? 16 : p->shifted;
	p->wcr &= 3;
	boolLoaded(&p->zero);
	boolLoaded(&p->timerLine);
	boolLoaded(&p->padLine);
	boolLoaded(&p->linkLine);
	boolLoaded(&p->signalLine);
	boolLoaded(&p->linkWaits);
	memset(p->unused, 0, sizeof p->unused);
}
