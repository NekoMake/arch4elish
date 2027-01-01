/*
 * elish-speaker-eq.c
 *
 * Minimal fixed 10-band stereo equalizer exposed as a LADSPA plugin for
 * PipeWire/WirePlumber's filter-graph.  Sits in front of
 * elish-speaker-compressor so the user can shape the speaker response with
 * saved curves from the Denial Panel extension.
 *
 * Bell filters (RBJ audio EQ cookbook peaking biquads) at 31/62/125/250/500
 * Hz and 1/2/4/8/16 kHz, each +/-12 dB max.  Port names are deliberately
 * short because WirePlumber/spa copies the control property string into a
 * 511-byte buffer.
 *
 * SPDX-License-Identifier: MIT
 */

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef float LADSPA_Data;

typedef int LADSPA_PortDescriptor;
typedef int LADSPA_PortRangeHintDescriptor;
typedef int LADSPA_Properties;

typedef struct {
    LADSPA_PortRangeHintDescriptor HintDescriptor;
    LADSPA_Data LowerBound;
    LADSPA_Data UpperBound;
} LADSPA_PortRangeHint;

#define LADSPA_PORT_INPUT 0x1
#define LADSPA_PORT_OUTPUT 0x2
#define LADSPA_PORT_CONTROL 0x4
#define LADSPA_PORT_AUDIO 0x8

#define LADSPA_HINT_BOUNDED_BELOW 0x1
#define LADSPA_HINT_BOUNDED_ABOVE 0x2
#define LADSPA_HINT_DEFAULT_ZERO 0x40

#define LADSPA_PROPERTY_REALTIME 0x1
#define LADSPA_PROPERTY_INPLACE_BROKEN 0x2
#define LADSPA_PROPERTY_HARD_RT_CAPABLE 0x4

#define LADSPA_IS_REALTIME(x) ((x) & LADSPA_PROPERTY_REALTIME)
#define LADSPA_IS_INPLACE_BROKEN(x) ((x) & LADSPA_PROPERTY_INPLACE_BROKEN)
#define LADSPA_IS_HARD_RT_CAPABLE(x) ((x) & LADSPA_PROPERTY_HARD_RT_CAPABLE)

#define BAND_COUNT 10
#define PI 3.14159265358979323846

typedef struct {
    const char *name;
    double frequency;
    double gain_db;
    double q;
} BandSpec;

/* Fixed band layout; Q is chosen per band so neighbours overlap smoothly.
 * Short port names keep the WirePlumber control object under 511 bytes. */
static const BandSpec BANDS[BAND_COUNT] = {
    { "b31", 31.0, 0.0, 1.41 },
    { "b62", 62.0, 0.0, 1.41 },
    { "b125", 125.0, 0.0, 1.41 },
    { "b250", 250.0, 0.0, 1.41 },
    { "b500", 500.0, 0.0, 1.41 },
    { "b1k", 1000.0, 0.0, 1.41 },
    { "b2k", 2000.0, 0.0, 1.41 },
    { "b4k", 4000.0, 0.0, 1.41 },
    { "b8k", 8000.0, 0.0, 1.41 },
    { "b16k", 16000.0, 0.0, 1.41 },
};

/* biquad state */
typedef struct {
    double b0, b1, b2, a1, a2;
    double z1_l, z2_l, z1_r, z2_r;
} Biquad;

typedef struct {
    LADSPA_Data *gain;
    LADSPA_Data *inputs[BAND_COUNT];
    LADSPA_Data *in_l;
    LADSPA_Data *out_l;
    LADSPA_Data *in_r;
    LADSPA_Data *out_r;
    double sample_rate;
    double last_gain[BAND_COUNT];
    double last_preamp;
    int dirty;
    Biquad biquads[BAND_COUNT];
} Equalizer;

static double clamp_double(double value, double low, double high) {
    if (value < low) return low;
    if (value > high) return high;
    return value;
}

static void biquad_reset(Biquad *band) {
    band->z1_l = band->z2_l = 0.0;
    band->z1_r = band->z2_r = 0.0;
}

static void biquad_update(Biquad *band, double frequency, double gain_db, double q, double sample_rate) {
    double a = pow(10.0, gain_db / 40.0);
    double w0 = 2.0 * PI * clamp_double(frequency, 10.0, sample_rate * 0.49) / sample_rate;
    double cos_w0 = cos(w0);
    double alpha = sin(w0) / (2.0 * clamp_double(q, 0.1, 40.0));
    double a0 = 1.0 + alpha / a;

    band->b0 = (1.0 + alpha * a) / a0;
    band->b1 = (-2.0 * cos_w0) / a0;
    band->b2 = (1.0 - alpha * a) / a0;
    band->a1 = (-2.0 * cos_w0) / a0;
    band->a2 = (1.0 - alpha / a) / a0;
}

/* Port tables (filled once) **********************************************/

#define PORT_COUNT (BAND_COUNT + 5)

static LADSPA_PortDescriptor g_port_descriptors[PORT_COUNT];
static const char *g_port_names[PORT_COUNT];
static LADSPA_PortRangeHint g_port_hints[PORT_COUNT];

typedef struct {
    unsigned long unique_id;
    const char *label;
    LADSPA_Properties properties;
    const char *name;
    const char *maker;
    const char *copyright;
    unsigned long port_count;
    const LADSPA_PortDescriptor *port_descriptors;
    const char *const *port_names;
    const LADSPA_PortRangeHint *port_range_hints;
    void *implementation_data;
    void *(*instantiate)(const void *descriptor, unsigned long sample_rate);
    void (*connect_port)(void *handle, unsigned long port, LADSPA_Data *data);
    void (*activate)(void *handle);
    void (*run)(void *handle, unsigned long sample_count);
    void (*run_adding)(void *handle, unsigned long sample_count);
    void (*set_run_adding_gain)(void *handle, LADSPA_Data gain);
    void (*deactivate)(void *handle);
    void (*cleanup)(void *handle);
} LADSPA_Descriptor;

static void Equalizer_connect_port(void *handle, unsigned long port, LADSPA_Data *data);
static void Equalizer_activate(void *handle);
static void Equalizer_run(void *handle, unsigned long sample_count);
static void Equalizer_deactivate(void *handle);
static void *Equalizer_new(const void *descriptor, unsigned long sample_rate);
static void Equalizer_free(void *handle);

static LADSPA_Descriptor g_descriptor;

static void init_descriptor(void) {
    unsigned long port = 0;
    int index;

    if (g_descriptor.label != NULL) {
        return;
    }

    g_port_names[port] = "g";
    g_port_descriptors[port] = LADSPA_PORT_CONTROL | LADSPA_PORT_INPUT;
    g_port_hints[port].HintDescriptor = LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_ZERO;
    g_port_hints[port].LowerBound = -48.0f;
    g_port_hints[port].UpperBound = 0.0f;
    port += 1;

    for (index = 0; index < BAND_COUNT; index += 1) {
        g_port_names[port] = BANDS[index].name;
        g_port_descriptors[port] = LADSPA_PORT_CONTROL | LADSPA_PORT_INPUT;
        g_port_hints[port].HintDescriptor = LADSPA_HINT_BOUNDED_BELOW | LADSPA_HINT_BOUNDED_ABOVE | LADSPA_HINT_DEFAULT_ZERO;
        g_port_hints[port].LowerBound = -12.0f;
        g_port_hints[port].UpperBound = 12.0f;
        port += 1;
    }

    g_port_names[port] = "in_l";
    g_port_descriptors[port] = LADSPA_PORT_AUDIO | LADSPA_PORT_INPUT;
    g_port_hints[port].HintDescriptor = 0;
    g_port_hints[port].LowerBound = 0.0f;
    g_port_hints[port].UpperBound = 0.0f;
    port += 1;

    g_port_names[port] = "out_l";
    g_port_descriptors[port] = LADSPA_PORT_AUDIO | LADSPA_PORT_OUTPUT;
    g_port_hints[port].HintDescriptor = 0;
    g_port_hints[port].LowerBound = 0.0f;
    g_port_hints[port].UpperBound = 0.0f;
    port += 1;

    g_port_names[port] = "in_r";
    g_port_descriptors[port] = LADSPA_PORT_AUDIO | LADSPA_PORT_INPUT;
    g_port_hints[port].HintDescriptor = 0;
    g_port_hints[port].LowerBound = 0.0f;
    g_port_hints[port].UpperBound = 0.0f;
    port += 1;

    g_port_names[port] = "out_r";
    g_port_descriptors[port] = LADSPA_PORT_AUDIO | LADSPA_PORT_OUTPUT;
    g_port_hints[port].HintDescriptor = 0;
    g_port_hints[port].LowerBound = 0.0f;
    g_port_hints[port].UpperBound = 0.0f;
    port += 1;

    g_descriptor.unique_id = 0xE1150E01UL;
    g_descriptor.label = "elish_speaker_eq";
    g_descriptor.properties = LADSPA_PROPERTY_REALTIME | LADSPA_PROPERTY_HARD_RT_CAPABLE;
    g_descriptor.name = "Elish speaker 10-band equalizer";
    g_descriptor.maker = "elish";
    g_descriptor.copyright = "MIT";
    g_descriptor.port_count = port;
    g_descriptor.port_descriptors = g_port_descriptors;
    g_descriptor.port_names = g_port_names;
    g_descriptor.port_range_hints = g_port_hints;
    g_descriptor.implementation_data = NULL;
    g_descriptor.instantiate = Equalizer_new;
    g_descriptor.connect_port = Equalizer_connect_port;
    g_descriptor.activate = Equalizer_activate;
    g_descriptor.run = Equalizer_run;
    g_descriptor.run_adding = NULL;
    g_descriptor.set_run_adding_gain = NULL;
    g_descriptor.deactivate = Equalizer_deactivate;
    g_descriptor.cleanup = Equalizer_free;
}

static void *Equalizer_new(const void *descriptor, unsigned long sample_rate) {
    Equalizer *self;
    int index;

    (void)descriptor;
    self = (Equalizer *)calloc(1, sizeof(Equalizer));
    if (self == NULL) {
        return NULL;
    }
    self->sample_rate = (double)sample_rate;
    for (index = 0; index < BAND_COUNT; index += 1) {
        self->last_gain[index] = 0.0;
        biquad_reset(&self->biquads[index]);
    }
    return self;
}

static void Equalizer_connect_port(void *handle, unsigned long port, LADSPA_Data *data) {
    Equalizer *self = (Equalizer *)handle;
    if (self == NULL) {
        return;
    }
    if (port == 0) {
        self->gain = data;
    } else if (port <= BAND_COUNT) {
        self->inputs[port - 1] = data;
    } else if (port == BAND_COUNT + 1) {
        self->in_l = data;
    } else if (port == BAND_COUNT + 2) {
        self->out_l = data;
    } else if (port == BAND_COUNT + 3) {
        self->in_r = data;
    } else if (port == BAND_COUNT + 4) {
        self->out_r = data;
    }
}

static void Equalizer_activate(void *handle) {
    Equalizer *self = (Equalizer *)handle;
    int index;
    if (self == NULL) {
        return;
    }
    for (index = 0; index < BAND_COUNT; index += 1) {
        biquad_reset(&self->biquads[index]);
    }
    self->dirty = 1;
}

static void Equalizer_run(void *handle, unsigned long sample_count) {
    Equalizer *self = (Equalizer *)handle;
    double preamp;
    unsigned long sample;
    int index;

    if (self == NULL || self->in_l == NULL || self->out_l == NULL ||
        self->in_r == NULL || self->out_r == NULL) {
        return;
    }

    {
        double new_preamp = clamp_double(self->gain == NULL ? 0.0 : (double)*self->gain, -48.0, 0.0);
        int changed = 0;

        if (new_preamp != self->last_preamp) {
            self->last_preamp = new_preamp;
            changed = 1;
        }
        for (index = 0; index < BAND_COUNT; index += 1) {
            double gain = clamp_double(self->inputs[index] == NULL ? 0.0 : (double)*self->inputs[index], -12.0, 12.0);
            if (gain != self->last_gain[index]) {
                self->last_gain[index] = gain;
                changed = 1;
            }
        }
        if (changed || self->dirty) {
            double sample_rate = self->sample_rate > 0.0 ? self->sample_rate : 48000.0;
            self->dirty = 0;
            for (index = 0; index < BAND_COUNT; index += 1) {
                biquad_update(&self->biquads[index], BANDS[index].frequency,
                              self->last_gain[index], BANDS[index].q, sample_rate);
                if (self->last_gain[index] != 0.0) {
                    self->dirty = 1;
                }
            }
        }
    }

    preamp = pow(10.0, self->last_preamp / 20.0);

    for (sample = 0; sample < sample_count; sample += 1) {
        double left = (double)self->in_l[sample] * preamp;
        double right = (double)self->in_r[sample] * preamp;
        for (index = 0; index < BAND_COUNT; index += 1) {
            Biquad *band = &self->biquads[index];
            double out;
            if (self->last_gain[index] == 0.0) {
                continue;
            }
            out = band->b0 * left + band->z1_l;
            band->z1_l = band->b1 * left - band->a1 * out + band->z2_l;
            band->z2_l = band->b2 * left - band->a2 * out;
            left = out;

            out = band->b0 * right + band->z1_r;
            band->z1_r = band->b1 * right - band->a1 * out + band->z2_r;
            band->z2_r = band->b2 * right - band->a2 * out;
            right = out;
        }
        self->out_l[sample] = (LADSPA_Data)left;
        self->out_r[sample] = (LADSPA_Data)right;
    }
}

static void Equalizer_deactivate(void *handle) {
    Equalizer *self = (Equalizer *)handle;
    int index;
    if (self == NULL) {
        return;
    }
    for (index = 0; index < BAND_COUNT; index += 1) {
        biquad_reset(&self->biquads[index]);
    }
}

static void Equalizer_free(void *handle) {
    free(handle);
}

const LADSPA_Descriptor *ladspa_descriptor(unsigned long index) {
    init_descriptor();
    if (index == 0) {
        return &g_descriptor;
    }
    return NULL;
}
