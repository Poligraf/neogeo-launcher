// NGL (Neo Geo Launcher): the OPN FM engine for many samples at once, with the results of clock() and output()
// for each of them. Between two register writes nothing an operator uses changes but its phase (every sample)
// and its envelope (every third sample), so the rest is looked up once per block. Included by ymfm_opn.cpp;
// checked against the original functions by ports/pandory/tests/ym_block_test.cpp.
#pragma once

namespace ymfm
{

namespace ngl
{
// connections of output_4op()'s eight algorithms: which operators modulate 2, 3 and 4, and which are heard
struct algorithm { uint8_t in2, in3, in4, out1, out2, out3; };      // in: bit n = operator n+1
static constexpr algorithm s_alg[8] =
{
	{ 1, 2, 4, 0, 0, 0 }, { 0, 3, 4, 0, 0, 0 }, { 0, 2, 5, 0, 0, 0 }, { 1, 0, 6, 0, 0, 0 },
	{ 1, 0, 4, 0, 1, 0 }, { 1, 1, 1, 0, 1, 1 }, { 1, 0, 0, 0, 1, 1 }, { 0, 0, 0, 1, 1, 1 }
};

inline int32_t volume(uint16_t const *waveform, uint32_t phase, uint32_t envelope)
{
	uint32_t sin_attenuation = waveform[phase & 1023];
	int32_t result = attenuation_to_volume((sin_attenuation & 0x7fff) + envelope);
	int32_t sign = -int32_t(sin_attenuation >> 15);
	return (result ^ sign) - sign;
}
}

// count samples of an active channel without SSG-EG; the LFO values are constant
template<class RegisterType>
template<int Algorithm>
void fm_channel<RegisterType>::ngl_run(uint32_t count, uint32_t env_counter, uint32_t const *step, int32_t *left, int32_t *right)
{
	constexpr ngl::algorithm A = ngl::s_alg[Algorithm];
	uint16_t const *const waveform = m_op[0]->m_cache.waveform;
	uint32_t const am_offset = m_regs.lfo_am_offset(m_choffs);
	uint32_t const feedback = m_regs.ch_feedback(m_choffs);
	bool const any = m_regs.ch_output_any(m_choffs) != 0;
	int32_t const lmask = m_regs.ch_output_0(m_choffs) ? -1 : 0, rmask = m_regs.ch_output_1(m_choffs) ? -1 : 0;
	uint32_t p0 = m_op[0]->m_phase, p1 = m_op[1]->m_phase, p2 = m_op[2]->m_phase, p3 = m_op[3]->m_phase;
	uint32_t const s0 = step[0], s1 = step[1], s2 = step[2], s3 = step[3];
	int32_t fb0 = m_feedback[0], fb1 = m_feedback[1], fbin = m_feedback_in;
	uint32_t env[4];
	auto levels = [&]() {
		for (int op = 0; op < 4; op++)
			// above EG_QUIET compute_volume() gives 0: a shift that leaves nothing of the 13-bit table value
			env[op] = (m_op[op]->m_env_attenuation > fm_operator<RegisterType>::EG_QUIET) ? (22 << 8)
				: (m_op[op]->envelope_attenuation(am_offset) << 2);
	};
	levels();

	uint32_t i = 0, tick = 2 - (env_counter & 3);        // samples until the envelopes are clocked
	uint32_t ticks = (env_counter >> 2) + 1;
	while (i < count)
	{
		if (i == tick)
		{
			for (int op = 0; op < 4; op++)
				m_op[op]->clock_envelope(ticks);
			ticks++;
			tick += 3;
			levels();
		}
		uint32_t const end = std::min(tick, count);
		for (; i < end; i++)
		{
			fb0 = fb1;
			fb1 = fbin;
			p0 += s0; p1 += s1; p2 += s2; p3 += s3;
			int32_t mod = (feedback != 0) ? ((fb0 + fb1) >> (10 - feedback)) : 0;
			int32_t const o1 = ngl::volume(waveform, (p0 >> 10) + mod, env[0]);
			fbin = o1;
			if (!any)
				continue;
			mod = (A.in2 & 1) ? (o1 >> 1) : 0;
			int32_t const o2 = ngl::volume(waveform, (p1 >> 10) + mod, env[1]);
			mod = (((A.in3 & 1) ? o1 : 0) + ((A.in3 & 2) ? o2 : 0)) >> 1;
			int32_t const o3 = ngl::volume(waveform, (p2 >> 10) + mod, env[2]);
			mod = (((A.in4 & 1) ? o1 : 0) + ((A.in4 & 2) ? o2 : 0) + ((A.in4 & 4) ? o3 : 0)) >> 1;
			int32_t result = ngl::volume(waveform, (p3 >> 10) + mod, env[3]) >> 1;
			if (A.out1) result += o1 >> 1;               // four 14-bit values halved: no clipping at 16 bits
			if (A.out2) result += o2 >> 1;
			if (A.out3) result += o3 >> 1;
			left[i] += result & lmask;
			right[i] += result & rmask;
		}
	}
	m_op[0]->m_phase = p0; m_op[1]->m_phase = p1; m_op[2]->m_phase = p2; m_op[3]->m_phase = p3;
	m_feedback[0] = fb0; m_feedback[1] = fb1; m_feedback_in = fbin;
}

template<class RegisterType>
void fm_channel<RegisterType>::ngl_block(uint32_t count, uint32_t env_counter, int32_t lfo_raw_pm, bool active, int32_t *left, int32_t *right)
{
	bool ssg_eg = false;
	for (int op = 0; op < 4; op++)
		if (m_regs.op_ssg_eg_enable(m_op[op]->opoffs()))
			ssg_eg = true;
		else
			m_op[op]->m_ssg_inverted = false;

	if (ssg_eg)                                      // rare, and it acts on every sample: the original functions
	{
		for (uint32_t i = 0; i < count; i++)
		{
			if (bitfield(++env_counter, 0, 2) == RegisterType::EG_CLOCK_DIVIDER)
				env_counter += 4 - RegisterType::EG_CLOCK_DIVIDER;
			clock(env_counter, lfo_raw_pm);
			if (active)
			{
				output_data out;
				output_4op(out.clear(), 1, 32767);
				left[i] += out.data[0];
				right[i] += out.data[1];
			}
		}
		return;
	}

	uint32_t step[4];
	for (int op = 0; op < 4; op++)
	{
		step[op] = m_op[op]->m_cache.phase_step;
		if (step[op] == opdata_cache::PHASE_STEP_DYNAMIC)
			step[op] = m_regs.compute_phase_step(m_choffs, m_op[op]->opoffs(), m_op[op]->m_cache, lfo_raw_pm);
	}

	if (!active)
	{
		m_feedback[0] = (count > 1) ? m_feedback_in : m_feedback[1];
		m_feedback[1] = m_feedback_in;
		for (int op = 0; op < 4; op++)
		{
			auto &o = *m_op[op];
			o.m_phase += step[op] * count;
			if (o.m_env_state == EG_RELEASE && o.m_env_attenuation == 0x3ff)
				continue;                            // silent for good: the envelope stays at its end
			uint32_t ticks = (env_counter >> 2) + 1;
			for (uint32_t i = 2 - (env_counter & 3); i < count; i += 3)
				o.clock_envelope(ticks++);
		}
		return;
	}

	switch (m_regs.ch_algorithm(m_choffs))
	{
		case 0: ngl_run<0>(count, env_counter, step, left, right); break;
		case 1: ngl_run<1>(count, env_counter, step, left, right); break;
		case 2: ngl_run<2>(count, env_counter, step, left, right); break;
		case 3: ngl_run<3>(count, env_counter, step, left, right); break;
		case 4: ngl_run<4>(count, env_counter, step, left, right); break;
		case 5: ngl_run<5>(count, env_counter, step, left, right); break;
		case 6: ngl_run<6>(count, env_counter, step, left, right); break;
		default: ngl_run<7>(count, env_counter, step, left, right); break;
	}
}

template<class RegisterType>
uint32_t fm_engine_base<RegisterType>::ngl_block(uint32_t count, uint32_t chanmask, int32_t *left, int32_t *right)
{
	static_assert(RegisterType::EG_CLOCK_DIVIDER == 3 && !RegisterType::DYNAMIC_OPS && RegisterType::WAVEFORM_LENGTH == 1024, "OPN only");
	uint32_t const before = m_env_counter;
	m_total_clocks += count;
	for (uint32_t pos = 0; pos < count; )
	{
		// the same moments for prepare() as in clock(): after a write, and every 4096 samples
		uint32_t run;
		if (m_modified_channels != 0 || m_prepare_count >= 4096)
		{
			m_active_channels = 0;
			for (uint32_t chnum = 0; chnum < CHANNELS; chnum++)
				if (bitfield(chanmask, chnum))
					if (m_channel[chnum]->prepare())
						m_active_channels |= 1 << chnum;
			m_modified_channels = 0;
			run = std::min<uint32_t>(1 + 4096, count - pos);
			m_prepare_count = run - 1;
		}
		else
		{
			run = std::min<uint32_t>(4096 - m_prepare_count, count - pos);
			m_prepare_count += run;
		}

		for (uint32_t end = pos + run; pos < end; )
		{
			// the stretch in which the LFO's values stay the same
			uint32_t part = 1;
			int32_t lfo_raw_pm = m_regs.clock_noise_and_lfo();
			if (!m_regs.lfo_enable())
				part = end - pos;
			else
				part = m_regs.ngl_clock_lfo_while_same(end - pos);
			for (uint32_t chnum = 0; chnum < CHANNELS; chnum++)
				if (bitfield(chanmask, chnum))
					m_channel[chnum]->ngl_block(part, m_env_counter, lfo_raw_pm, bitfield(m_active_channels, chnum), left + pos, right + pos);
			uint32_t sub = (m_env_counter & 3) + part;       // three samples are one step of the counter's upper part
			m_env_counter = (((m_env_counter >> 2) + sub / 3) << 2) | (sub % 3);
			pos += part;
		}
	}
	return before;
}

}
