/*
 * prawa autorskie (C) gpl v3.0 naleza sie do mnie (radosław sitarski)
 * prosze nie kraść
 * 2026
 * kurczatkojestslodkie@gmail.com
 * 
 * to najbardzej mglisty sprzet jaki widzialem w moim zyciu
 * czlowiek odpowiedzialny za decyzje o niepublikowaniu dokumentacji powinien
 * zostac zapisany w death note
 */

#include <drivers/sound/audigy/audigy2.h>

/* ------------------------------------------------------------------------ */
/* Identyfikacja PCI                                                        */
/* ------------------------------------------------------------------------ */
#define PCI_VENDOR_CREATIVE       0x1102
#define PCI_DEVICE_EMU10K2        0x0004
#define PCI_DEVICE_CA0108         0x0008

/* ------------------------------------------------------------------------ */
/* Rejestry BAR0                                                            */
/* ------------------------------------------------------------------------ */
#define PTR                       0x00
#define DATA                      0x04
#define IPR                       0x08
#define INTE                      0x0C
#define WC                        0x10
#define HCFG                      0x14
#define A_GPIO                    0x18
#define AC97DATA                  0x1C
#define AC97ADDRESS               0x1E
#define AC97ADDRESS_READY         0x80

#define PTR_CHANNELNUM_MASK       0x0000003F
#define A_PTR_ADDRESS_MASK        0x0FFF0000
#define PTR_ADDRESS_SHIFT         16

#define INTE_PCIERRORENABLE       0x00000800

#define HCFG_AUDIOENABLE          0x00000001
#define HCFG_MUTEBUTTONENABLE     0x00000002
#define HCFG_LOCKTANKCACHE        0x00000004
#define HCFG_LOCKSOUNDCACHE       0x00000008
#define HCFG_AUTOMUTE             0x00000010
#define HCFG_AC3ENABLE_GPSPDIF    0x00000020
#define HCFG_AC3ENABLE_CDSPDIF    0x00000040
#define HCFG_JOYENABLE            0x00000200

#define A_IOCFG_GPOUT_CA0151      0x0040
#define A_IOCFG_GPOUT_CA0108      0x0060
#define A_IOCFG_DISABLE_AC97_FRONT 0x0080
#define A_IOCFG_ANALOG_MASK       0x0044

/* Rejestry per-kanal */
#define CPF                       0x00
#define PTRX                      0x01
#define CVCF                      0x02
#define VTFT                      0x03
#define Z2                        0x04
#define Z1                        0x05
#define PSST                      0x06
#define DSL                       0x07
#define CCCA                      0x08
#define FXRT                      0x0B
#define MAPA                      0x0C
#define MAPB                      0x0D
#define ENVVOL                    0x10
#define ATKHLDV                   0x11
#define DCYSUSV                   0x12
#define ENVVAL                    0x14
#define ATKHLDM                   0x15
#define DCYSUSM                   0x16
#define IP                        0x18
#define IFATN                     0x19
#define PEFE                      0x1A
#define FMMOD                     0x1B
#define TREMFRQ                   0x1C

/* Rejestry globalne */
#define PTB                       0x40
#define TCB                       0x41
#define TCBS                      0x44
#define MICBS                     0x49
#define ADCBS                     0x4A
#define FXBS                      0x4B
#define A_CSBA                    0x4C
#define A_CSDC                    0x4D
#define A_CSFE                    0x4E
#define A_CSHG                    0x4F
#define SPCS0                     0x54
#define SPCS1                     0x55
#define SPCS2                     0x56
#define A_DBG                     0x53
#define CLIEL                     0x58
#define CLIEH                     0x59
#define SOLEL                     0x5C
#define SOLEH                     0x5D
#define SPBYPASS                  0x5E
#define AC97SLOT                  0x5F
#define A_FXRT2                   0x7C
#define A_SENDAMOUNTS             0x7D
#define A_FXRT1                   0x7E

#define CPF_STEREO_MASK           0x00008000
#define CPF_CURRENTPITCH_SHIFT    16
#define PTRX_PITCHTARGET_SHIFT    16
#define PTRX_FXSENDAMOUNT_A_SHIFT 8
#define LOOPADDR_MASK             0x00FFFFFF
#define CCCA_INTERPROM_0          0x00000000
#define DCYSUSV_CHANNELENABLE     0x00000080
#define DCYSUSV_SUSTAINFULL       0x00007F00
#define TCBS_BUFFSIZE_16K         0x00000000
#define TCBS_BUFFSIZE_256K        0x00000004
#define MAP_PTI_MASK0             0x00000FFF
#define MAP_PTE_MASK0             0xFFFFF000
#define TCB_MASK                  0xFFFFF000
#define FXRT_DEFAULT              0x32100000
#define A_FXRT1_DEFAULT           0x03020100
#define A_FXRT2_DEFAULT           0x07060504

#define A_DBG_SINGLE_STEP         0x00020000

/* Pamiec DSP */
#define FXGPREGBASE               0x100
#define A_FXGPREGBASE            0x400
#define A_TANKMEMCTLREGBASE       0x100
#define TANKMEMDATAREGBASE        0x200
#define TANKMEMADDRREGBASE        0x300
#define A_MICROCODEBASE           0x600

/* Instrukcje FX8010 */
#define iMAC0                     0x00
#define iMAC1                     0x01
#define iMACINT0                  0x04
#define iACC3                     0x06
#define iMACMV                    0x07
#define iINTERP                   0x0E
#define iSKIP                     0x0F

/* Stale i rejestry specjalne FX8010 (Audigy) */
#define A_C_00000000              0xC0
#define A_C_00000008              0xC5
#define A_C_00000010              0xC6
#define A_C_40000000              0xCD
#define A_C_7FFFFFFF              0xCF
#define A_GPR_ACCU                0xD6
#define A_GPR_COND                0xD7

/* Magistrale FX */
#define FXBUS_PCM_LEFT            0x00
#define FXBUS_PCM_RIGHT           0x01
#define FXBUS_PCM_LEFT_REAR       0x02
#define FXBUS_PCM_RIGHT_REAR      0x03
#define FXBUS_MIDI_LEFT           0x04
#define FXBUS_MIDI_RIGHT          0x05
#define FXBUS_PCM_CENTER          0x06
#define FXBUS_PCM_LFE             0x07
#define FXBUS_PCM_LEFT_FRONT      0x08
#define FXBUS_PCM_RIGHT_FRONT     0x09
#define FXBUS_PCM_LEFT_SIDE       0x0E
#define FXBUS_PCM_RIGHT_SIDE      0x0F

/* Wyjscia Audigy */
#define A_EXTOUT_FRONT_L          0x00
#define A_EXTOUT_FRONT_R          0x01
#define A_EXTOUT_CENTER           0x02
#define A_EXTOUT_LFE              0x03
#define A_EXTOUT_HEADPHONE_L      0x04
#define A_EXTOUT_HEADPHONE_R      0x05
#define A_EXTOUT_REAR_L           0x06
#define A_EXTOUT_REAR_R           0x07
#define A_EXTOUT_AFRONT_L         0x08
#define A_EXTOUT_AFRONT_R         0x09
#define A_EXTOUT_ACENTER          0x0A
#define A_EXTOUT_ALFE             0x0B
#define A_EXTOUT_ASIDE_L          0x0C
#define A_EXTOUT_ASIDE_R          0x0D
#define A_EXTOUT_AREAR_L          0x0E
#define A_EXTOUT_AREAR_R          0x0F
#define A_EXTOUT_ADC_CAP_L        0x16
#define A_EXTOUT_ADC_CAP_R        0x17

#define A_FXBUS(x)                (0x00 + (x))
#define A_EXTIN(x)                (0x40 + (x))
#define A_EXTOUT(x)               (0x60 + (x))
#define A_FXBUS2(x)               (0x80 + (x))
#define A_GPR(x)                  (A_FXGPREGBASE + (x))

#define PITCH_48000               0x00004000U

#define EMUPAGESIZE               4096U
#define AUDIGY_MAXPAGES           4096U
#define PCM_BUF_BYTES             (64U * EMUPAGESIZE)
#define TRAM_MAX_BYTES            (256U * 1024U)

#define DSP_INSTR_COUNT           1024U
#define DSP_GPR_COUNT             0x200U

/* ------------------------------------------------------------------------ */
/* Tabele z emufx.c (przeliczenie wartosci kontrolek na wartosci GPR)       */
/* ------------------------------------------------------------------------ */

/* dB gain: 20*log10(db_table[v] / 0x8000000), v = 0..100 */
static const uint32_t db_table[101] = {
	0x00000000, 0x01571f82, 0x01674b41, 0x01783a1b, 0x0189f540,
	0x019c8651, 0x01aff763, 0x01c45306, 0x01d9a446, 0x01eff6b8,
	0x0207567a, 0x021fd03d, 0x0239714c, 0x02544792, 0x027061a1,
	0x028dcebb, 0x02ac9edc, 0x02cce2bf, 0x02eeabe8, 0x03120cb0,
	0x0337184e, 0x035de2df, 0x03868173, 0x03b10a18, 0x03dd93e9,
	0x040c3713, 0x043d0cea, 0x04702ff3, 0x04a5bbf2, 0x04ddcdfb,
	0x0518847f, 0x0555ff62, 0x05966005, 0x05d9c95d, 0x06206005,
	0x066a4a52, 0x06b7b067, 0x0708bc4c, 0x075d9a01, 0x07b6779d,
	0x08138561, 0x0874f5d5, 0x08dafde1, 0x0945d4ed, 0x09b5b4fd,
	0x0a2adad1, 0x0aa58605, 0x0b25f936, 0x0bac7a24, 0x0c3951d8,
	0x0ccccccc, 0x0d673b17, 0x0e08f093, 0x0eb24510, 0x0f639481,
	0x101d3f2d, 0x10dfa9e6, 0x11ab3e3f, 0x12806ac3, 0x135fa333,
	0x144960c5, 0x153e2266, 0x163e6cfe, 0x174acbb7, 0x1863d04d,
	0x198a1357, 0x1abe349f, 0x1c00db77, 0x1d52b712, 0x1eb47ee6,
	0x2026f30f, 0x21aadcb6, 0x23410e7e, 0x24ea64f9, 0x26a7c71d,
	0x287a26c4, 0x2a62812c, 0x2c61df84, 0x2e795779, 0x30aa0bcf,
	0x32f52cfe, 0x355bf9d8, 0x37dfc033, 0x3a81dda4, 0x3d43c038,
	0x4026e73c, 0x432ce40f, 0x46575af8, 0x49a8040f, 0x4d20ac2a,
	0x50c335d3, 0x54919a57, 0x588dead1, 0x5cba514a, 0x611911ea,
	0x65ac8c2f, 0x6a773c39, 0x6f7bbc23, 0x74bcc56c, 0x7a3d3272,
	0x7fffffff,
};

/* Tone: indeks 0..40 (0 = -12 dB, 40 = +12 dB), 5 wspolczynnikow */
static const uint32_t bass_table[41][5] = {
	{ 0x3e4f844f, 0x84ed4cc3, 0x3cc69927, 0x7b03553a, 0xc4da8486 },
	{ 0x3e69a17a, 0x84c280fb, 0x3cd77cd4, 0x7b2f2a6f, 0xc4b08d1d },
	{ 0x3e82ff42, 0x849991d5, 0x3ce7466b, 0x7b5917c6, 0xc48863ee },
	{ 0x3e9bab3c, 0x847267f0, 0x3cf5ffe8, 0x7b813560, 0xc461f22c },
	{ 0x3eb3b275, 0x844ced29, 0x3d03b295, 0x7ba79a1c, 0xc43d223b },
	{ 0x3ecb2174, 0x84290c8b, 0x3d106714, 0x7bcc5ba3, 0xc419dfa5 },
	{ 0x3ee2044b, 0x8406b244, 0x3d1c2561, 0x7bef8e77, 0xc3f8170f },
	{ 0x3ef86698, 0x83e5cb96, 0x3d26f4d8, 0x7c114600, 0xc3d7b625 },
	{ 0x3f0e5390, 0x83c646c9, 0x3d30dc39, 0x7c319498, 0xc3b8ab97 },
	{ 0x3f23d60b, 0x83a81321, 0x3d39e1af, 0x7c508b9c, 0xc39ae704 },
	{ 0x3f38f884, 0x838b20d2, 0x3d420ad2, 0x7c6e3b75, 0xc37e58f1 },
	{ 0x3f4dc52c, 0x836f60ef, 0x3d495cab, 0x7c8ab3a6, 0xc362f2be },
	{ 0x3f6245e8, 0x8354c565, 0x3d4fdbb8, 0x7ca602d6, 0xc348a69b },
	{ 0x3f76845f, 0x833b40ec, 0x3d558bf0, 0x7cc036df, 0xc32f677c },
	{ 0x3f8a8a03, 0x8322c6fb, 0x3d5a70c4, 0x7cd95cd7, 0xc317290b },
	{ 0x3f9e6014, 0x830b4bc3, 0x3d5e8d25, 0x7cf1811a, 0xc2ffdfa5 },
	{ 0x3fb20fae, 0x82f4c420, 0x3d61e37f, 0x7d08af56, 0xc2e9804a },
	{ 0x3fc5a1cc, 0x82df2592, 0x3d6475c3, 0x7d1ef294, 0xc2d40096 },
	{ 0x3fd91f55, 0x82ca6632, 0x3d664564, 0x7d345541, 0xc2bf56b9 },
	{ 0x3fec9120, 0x82b67cac, 0x3d675356, 0x7d48e138, 0xc2ab796e },
	{ 0x40000000, 0x82a36037, 0x3d67a012, 0x7d5c9fc9, 0xc2985fee },
	{ 0x401374c7, 0x8291088a, 0x3d672b93, 0x7d6f99c3, 0xc28601f2 },
	{ 0x4026f857, 0x827f6dd7, 0x3d65f559, 0x7d81d77c, 0xc27457a3 },
	{ 0x403a939f, 0x826e88c5, 0x3d63fc63, 0x7d9360d4, 0xc2635996 },
	{ 0x404e4faf, 0x825e5266, 0x3d613f32, 0x7da43d42, 0xc25300c6 },
	{ 0x406235ba, 0x824ec434, 0x3d5dbbc3, 0x7db473d7, 0xc243468e },
	{ 0x40764f1f, 0x823fd80c, 0x3d596f8f, 0x7dc40b44, 0xc23424a2 },
	{ 0x408aa576, 0x82318824, 0x3d545787, 0x7dd309e2, 0xc2259509 },
	{ 0x409f4296, 0x8223cf0b, 0x3d4e7012, 0x7de175b5, 0xc2179218 },
	{ 0x40b430a0, 0x8216a7a1, 0x3d47b505, 0x7def5475, 0xc20a1670 },
	{ 0x40c97a0a, 0x820a0d12, 0x3d4021a1, 0x7dfcab8d, 0xc1fd1cf5 },
	{ 0x40df29a6, 0x81fdfad6, 0x3d37b08d, 0x7e098028, 0xc1f0a0ca },
	{ 0x40f54ab1, 0x81f26ca9, 0x3d2e5bd1, 0x7e15d72b, 0xc1e49d52 },
	{ 0x410be8da, 0x81e75e89, 0x3d241cce, 0x7e21b544, 0xc1d90e24 },
	{ 0x41231051, 0x81dcccb3, 0x3d18ec37, 0x7e2d1ee6, 0xc1cdef10 },
	{ 0x413acdd0, 0x81d2b39e, 0x3d0cc20a, 0x7e38184e, 0xc1c33c13 },
	{ 0x41532ea7, 0x81c90ffb, 0x3cff9585, 0x7e42a58b, 0xc1b8f15a },
	{ 0x416c40cd, 0x81bfdeb2, 0x3cf15d21, 0x7e4cca7c, 0xc1af0b3f },
	{ 0x418612ea, 0x81b71cdc, 0x3ce20e85, 0x7e568ad3, 0xc1a58640 },
	{ 0x41a0b465, 0x81aec7c5, 0x3cd19e7c, 0x7e5fea1e, 0xc19c5f03 },
	{ 0x41bc3573, 0x81a6dcea, 0x3cc000e9, 0x7e68ebc2, 0xc1939250 }
};

static const uint32_t treble_table[41][5] = {
	{ 0x0125cba9, 0xfed5debd, 0x00599b6c, 0x0d2506da, 0xfa85b354 },
	{ 0x0142f67e, 0xfeb03163, 0x0066cd0f, 0x0d14c69d, 0xfa914473 },
	{ 0x016328bd, 0xfe860158, 0x0075b7f2, 0x0d03eb27, 0xfa9d32d2 },
	{ 0x0186b438, 0xfe56c982, 0x00869234, 0x0cf27048, 0xfaa97fca },
	{ 0x01adf358, 0xfe21f5fe, 0x00999842, 0x0ce051c2, 0xfab62ca5 },
	{ 0x01d949fa, 0xfde6e287, 0x00af0d8d, 0x0ccd8b4a, 0xfac33aa7 },
	{ 0x02092669, 0xfda4d8bf, 0x00c73d4c, 0x0cba1884, 0xfad0ab07 },
	{ 0x023e0268, 0xfd5b0e4a, 0x00e27b54, 0x0ca5f509, 0xfade7ef2 },
	{ 0x0278645c, 0xfd08a2b0, 0x01012509, 0x0c911c63, 0xfaecb788 },
	{ 0x02b8e091, 0xfcac9d1a, 0x0123a262, 0x0c7b8a14, 0xfafb55df },
	{ 0x03001a9a, 0xfc45e9ce, 0x014a6709, 0x0c65398f, 0xfb0a5aff },
	{ 0x034ec6d7, 0xfbd3576b, 0x0175f397, 0x0c4e2643, 0xfb19c7e4 },
	{ 0x03a5ac15, 0xfb5393ee, 0x01a6d6ed, 0x0c364b94, 0xfb299d7c },
	{ 0x0405a562, 0xfac52968, 0x01ddafae, 0x0c1da4e2, 0xfb39dca5 },
	{ 0x046fa3fe, 0xfa267a66, 0x021b2ddd, 0x0c042d8d, 0xfb4a8631 },
	{ 0x04e4b17f, 0xf975be0f, 0x0260149f, 0x0be9e0f2, 0xfb5b9ae0 },
	{ 0x0565f220, 0xf8b0fbe5, 0x02ad3c29, 0x0bceba73, 0xfb6d1b60 },
	{ 0x05f4a745, 0xf7d60722, 0x030393d4, 0x0bb2b578, 0xfb7f084d },
	{ 0x06923236, 0xf6e279bd, 0x03642465, 0x0b95cd75, 0xfb916233 },
	{ 0x07401713, 0xf5d3aef9, 0x03d01283, 0x0b77fded, 0xfba42984 },
	{ 0x08000000, 0xf4a6bd88, 0x0448a161, 0x0b594278, 0xfbb75e9f },
	{ 0x08d3c097, 0xf3587131, 0x04cf35a4, 0x0b3996c9, 0xfbcb01cb },
	{ 0x09bd59a2, 0xf1e543f9, 0x05655880, 0x0b18f6b2, 0xfbdf1333 },
	{ 0x0abefd0f, 0xf04956ca, 0x060cbb12, 0x0af75e2c, 0xfbf392e8 },
	{ 0x0bdb123e, 0xee806984, 0x06c739fe, 0x0ad4c962, 0xfc0880dd },
	{ 0x0d143a94, 0xec85d287, 0x0796e150, 0x0ab134b0, 0xfc1ddce5 },
	{ 0x0e6d5664, 0xea547598, 0x087df0a0, 0x0a8c9cb6, 0xfc33a6ad },
	{ 0x0fe98a2a, 0xe7e6ba35, 0x097edf83, 0x0a66fe5b, 0xfc49ddc2 },
	{ 0x118c4421, 0xe536813a, 0x0a9c6248, 0x0a4056d7, 0xfc608185 },
	{ 0x1359422e, 0xe23d19eb, 0x0bd96efb, 0x0a18a3bf, 0xfc77912c },
	{ 0x1554982b, 0xdef33645, 0x0d3942bd, 0x09efe312, 0xfc8f0bc1 },
	{ 0x1782b68a, 0xdb50deb1, 0x0ebf676d, 0x09c6133f, 0xfca6f019 },
	{ 0x19e8715d, 0xd74d64fd, 0x106fb999, 0x099b3337, 0xfcbf3cd6 },
	{ 0x1c8b07b8, 0xd2df56ab, 0x124e6ec8, 0x096f4274, 0xfcd7f060 },
	{ 0x1f702b6d, 0xcdfc6e92, 0x14601c10, 0x0942410b, 0xfcf108e5 },
	{ 0x229e0933, 0xc89985cd, 0x16a9bcfa, 0x09142fb5, 0xfd0a8451 },
	{ 0x261b5118, 0xc2aa8409, 0x1930bab6, 0x08e50fdc, 0xfd24604d },
	{ 0x29ef3f5d, 0xbc224f28, 0x1bfaf396, 0x08b4e3aa, 0xfd3e9a3b },
	{ 0x2e21a59b, 0xb4f2ba46, 0x1f0ec2d6, 0x0883ae15, 0xfd592f33 },
	{ 0x32baf44b, 0xad0c7429, 0x227308a3, 0x085172eb, 0xfd741bfd },
	{ 0x37c4448b, 0xa45ef51d, 0x262f3267, 0x081e36dc, 0xfd8f5d14 }
};

/* ------------------------------------------------------------------------ */
/* Tablica wykrywania                                                       */
/* ------------------------------------------------------------------------ */
struct audigy_chip_entry {
    uint16_t device;
    uint32_t subsystem;
    uint8_t  revision;
    uint8_t  ca0102;
    uint8_t  ca0108;
    uint8_t  ca0151;
    uint8_t  supported;
};

static const struct audigy_chip_entry audigy_chips[] = {
    { 0x0008, 0x10241102, 0, 0, 1, 0, 1 },
    { 0x0008, 0x10211102, 0, 0, 1, 0, 1 },
    { 0x0008, 0x10011102, 0, 0, 1, 0, 1 },
    { 0x0008, 0x20011102, 0, 0, 1, 0, 0 },
    { 0x0008, 0x42011102, 0, 0, 1, 0, 0 },
    { 0x0008, 0x40041102, 0, 0, 1, 0, 0 },
    { 0x0008, 0x40071102, 0, 0, 1, 0, 0 },
    { 0x0008, 0x40021102, 0, 0, 1, 0, 0 },
    { 0x0008, 0x40051102, 0, 0, 1, 0, 0 },
    { 0x0008, 0,          0, 0, 1, 0, 1 },

    { 0x0004, 0x20071102, 0, 0, 0, 1, 1 },
    { 0x0004, 0x20061102, 0, 0, 0, 1, 1 },
    { 0x0004, 0x20051102, 0, 0, 0, 1, 1 },
    { 0x0004, 0x20021102, 0, 0, 0, 1, 1 },
    { 0x0004, 0x20011102, 0, 0, 0, 1, 1 },
    { 0x0004, 0x10071102, 0, 1, 0, 1, 1 },
    { 0x0004, 0x10051102, 0, 1, 0, 1, 1 },
    { 0x0004, 0x10031102, 0, 1, 0, 1, 1 },
    { 0x0004, 0x10021102, 0, 1, 0, 1, 1 },
    { 0x0004, 0,          4, 1, 0, 1, 1 },
    { 0x0004, 0x00531102, 0, 1, 0, 0, 1 },
    { 0x0004, 0x00521102, 0, 1, 0, 0, 1 },
    { 0x0004, 0x00511102, 0, 1, 0, 0, 1 },
    { 0x0004, 0x40021102, 0, 1, 0, 0, 0 },
    { 0x0004, 0x40011102, 0, 1, 0, 0, 0 },
    { 0x0004, 0,          0, 1, 0, 0, 1 },
};

static uint8_t g_ca0102 = 0;
static uint8_t g_ca0108 = 0;
static uint8_t g_ca0151 = 0;
static uint8_t g_revision = 0;

Audigy2* Audigy2::g_instance = 0;
static Audigy2 g_audigy2_fallback;

/* Bufory w BSS, wyrownane do strony (adres fizyczny = wirtualny). */
static uint32_t g_playback_mem[PCM_BUF_BYTES / 4] __attribute__((aligned(4096)));
static uint32_t g_capture_mem[PCM_BUF_BYTES / 4]  __attribute__((aligned(4096)));
static uint32_t g_tram_mem[TRAM_MAX_BYTES / 4]    __attribute__((aligned(4096)));
static uint32_t g_tram_bytes = 0;

static uint32_t g_ptb[AUDIGY_MAXPAGES] __attribute__((aligned(4096)));
static uint8_t  g_silent_page[EMUPAGESIZE] __attribute__((aligned(4096)));

static uint32_t g_dsp_code[DSP_INSTR_COUNT * 2U] __attribute__((aligned(4)));
static uint32_t g_dsp_gpr[DSP_GPR_COUNT];
static uint32_t g_dsp_ptr = 0;

static uint32_t g_playback_wpos = 0;
static uint8_t  g_playing = 0;

/* GPR programu (indeksy jak w emufx.c). */
#define G_PB            0      /* 8 kanalow wyjsciowych; stereo_mix = G_PB+8 */
#define G_SM            8
#define G_CAP           10
#define G_SHIFT16       12
#define G_BASS          13     /* 10 GPR: [z*2 + kanal], z = 0..4 */
#define G_TREBLE        23     /* 10 GPR */
#define G_BASS_TMP      33     /* 32 GPR */
#define G_TREBLE_TMP    65     /* 32 GPR */
#define G_TMP           97     /* 3 GPR */
#define G_V_PCMFRONT    100
#define G_V_PCMREAR     102
#define G_V_PCMSIDE     104
#define G_V_PCMCENTER   106
#define G_V_PCMLFE      107
#define G_V_WAVE        108
#define G_V_SYNTH       110
#define G_V_WAVECAP     112
#define G_V_SYNTHCAP    114
#define G_V_FRONT       116
#define G_V_SURR        118
#define G_V_CENTER      120
#define G_V_LFE         121
#define G_V_SIDE        122
#define G_V_MASTER      124
#define G_TONE_SW       125
#define G_TONE_CNT      126

#define GPR_FULL        0x80000000U
#define TONE_DEFAULT    20

/* ------------------------------------------------------------------------ */
/* Kontrolki                                                                */
/* ------------------------------------------------------------------------ */
enum ctl_kind { CTL_VOLUME, CTL_BASS, CTL_TREBLE, CTL_SWITCH };

struct ctl_desc {
    const char *name;
    uint8_t     kind;
    uint8_t     channels;
    uint16_t    gpr;      /* pierwszy GPR (dla VOLUME i SWITCH) */
    uint8_t     min;
    uint8_t     max;
};

static const struct ctl_desc g_ctl_desc[AUDIGY_CTL_COUNT] = {
    { "PCM Front Playback Volume",     CTL_VOLUME, 2, G_V_PCMFRONT,  0, 100 },
    { "PCM Surround Playback Volume",  CTL_VOLUME, 2, G_V_PCMREAR,   0, 100 },
    { "PCM Center Playback Volume",    CTL_VOLUME, 1, G_V_PCMCENTER, 0, 100 },
    { "PCM LFE Playback Volume",       CTL_VOLUME, 1, G_V_PCMLFE,    0, 100 },
    { "PCM Side Playback Volume",      CTL_VOLUME, 2, G_V_PCMSIDE,   0, 100 },
    { "Wave Playback Volume",          CTL_VOLUME, 2, G_V_WAVE,      0, 100 },
    { "Synth Playback Volume",         CTL_VOLUME, 2, G_V_SYNTH,     0, 100 },
    { "Front Playback Volume",         CTL_VOLUME, 2, G_V_FRONT,     0, 100 },
    { "Surround Playback Volume",      CTL_VOLUME, 2, G_V_SURR,      0, 100 },
    { "Center Playback Volume",        CTL_VOLUME, 1, G_V_CENTER,    0, 100 },
    { "LFE Playback Volume",           CTL_VOLUME, 1, G_V_LFE,       0, 100 },
    { "Side Playback Volume",          CTL_VOLUME, 2, G_V_SIDE,      0, 100 },
    { "Wave Master Playback Volume",   CTL_VOLUME, 1, G_V_MASTER,    0, 100 },
    { "Tone Control - Bass",           CTL_BASS,   2, G_BASS,        0, 40  },
    { "Tone Control - Treble",         CTL_TREBLE, 2, G_TREBLE,      0, 40  },
    { "Tone Control - Switch",         CTL_SWITCH, 1, G_TONE_SW,     0, 1   },
};

/* Aktualne wartosci kontrolek (stan programowy, zsynchronizowany z GPR). */
static int32_t g_ctl_value[AUDIGY_CTL_COUNT][2];

/* ------------------------------------------------------------------------ */
/* Pomocnicze I/O                                                           */
/* ------------------------------------------------------------------------ */
static inline void outl(uint16_t port, uint32_t val) {
    __asm__ volatile("outl %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint32_t inl(uint16_t port) {
    uint32_t val;
    __asm__ volatile("inl %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void outw(uint16_t port, uint16_t val) {
    __asm__ volatile("outw %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint16_t inw(uint16_t port) {
    uint16_t val;
    __asm__ volatile("inw %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}
static inline void outb(uint16_t port, uint8_t val) {
    __asm__ volatile("outb %0, %1" : : "a"(val), "Nd"(port));
}
static inline uint8_t inb(uint16_t port) {
    uint8_t val;
    __asm__ volatile("inb %1, %0" : "=a"(val) : "Nd"(port));
    return val;
}

static const struct audigy_chip_entry *audigy_find_chip(uint16_t device, uint32_t subsystem, uint8_t revision)
{
    const struct audigy_chip_entry *best = 0;
    for (uint32_t i = 0; i < sizeof(audigy_chips) / sizeof(audigy_chips[0]); i++) {
        const struct audigy_chip_entry *c = &audigy_chips[i];
        if (c->device != device) continue;
        if (c->subsystem) {
            if (c->subsystem == subsystem) return c;
            continue;
        }
        if (c->revision && c->revision != revision) continue;
        if (!best) best = c;
    }
    return best;
}

Audigy2::Audigy2()
    : io_base(0), pci_seg(0), pci_bus(0), pci_dev(0), pci_func(0),
      irq(0), initialized(0), voice_mask(0), eax_enabled(0), master_vol(100)
{
    for (int i = 0; i < 64; i++) {
        voices[i].voice_id = i;
        voices[i].active = 0;
        voices[i].pos_x = 0.0f;
        voices[i].pos_y = 0.0f;
        voices[i].pos_z = 0.0f;
        voices[i].velocity_x = 0.0f;
        voices[i].velocity_y = 0.0f;
        voices[i].velocity_z = 0.0f;
        voices[i].orientation_x = 0.0f;
        voices[i].orientation_y = 0.0f;
        voices[i].orientation_z = 0.0f;
        voices[i].gain = 1.0f;
        voices[i].min_distance = 1.0f;
        voices[i].max_distance = 100.0f;
        voices[i].buffer_addr = 0;
        voices[i].buffer_size = 0;
    }
    playback_buf.dma_addr = 0;
    playback_buf.size = 0;
    playback_buf.pos = 0;
    playback_buf.period = 0;
    playback_buf.channels = 2;
    playback_buf.rate = 48000;
    playback_buf.format = 16;
    capture_buf.dma_addr = 0;
    capture_buf.size = 0;
    capture_buf.pos = 0;
    capture_buf.period = 0;
    capture_buf.channels = 2;
    capture_buf.rate = 48000;
    capture_buf.format = 16;
    current_env.room = 0;
    current_env.room_hf = 0;
    current_env.reflections = 0;
    current_env.reflections_delay = 0;
    current_env.reverb = 0;
    current_env.reverb_delay = 0;
    current_env.decay_time = 0;
    current_env.decay_hf_ratio = 0;
    current_env.reflections_hf = 0;
    current_env.reverb_hf = 0;
    current_env.diffusion = 0;
    current_env.density = 0;
    current_env.flags = 0;
}

Audigy2::~Audigy2()
{
}

Audigy2* Audigy2::instance()
{
    if (!g_instance) {
        g_instance = &g_audigy2_fallback;
    }
    return g_instance;
}

uint32_t Audigy2::pci_read32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset)
{
    uint32_t address = (1U << 31) | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                       ((uint32_t)func << 8) | (offset & 0xFCU);
    outl(0xCF8, address);
    return inl(0xCFC);
}

void Audigy2::pci_write32(uint8_t bus, uint8_t slot, uint8_t func, uint8_t offset, uint32_t value)
{
    uint32_t address = (1U << 31) | ((uint32_t)bus << 16) | ((uint32_t)slot << 11) |
                       ((uint32_t)func << 8) | (offset & 0xFCU);
    outl(0xCF8, address);
    outl(0xCFC, value);
}

uint8_t Audigy2::probe(uint16_t vendor, uint16_t device)
{
    return (vendor == PCI_VENDOR_CREATIVE &&
            (device == PCI_DEVICE_EMU10K2 || device == PCI_DEVICE_CA0108)) ? 1 : 0;
}

void Audigy2::write_direct32(uint32_t offset, uint32_t value)
{
    if (io_base == 0) return;
    outl((uint16_t)(io_base + offset), value);
}

uint32_t Audigy2::read_direct32(uint32_t offset)
{
    if (io_base == 0) return 0;
    return inl((uint16_t)(io_base + offset));
}

void Audigy2::write_direct16(uint32_t offset, uint16_t value)
{
    if (io_base == 0) return;
    outw((uint16_t)(io_base + offset), value);
}

uint16_t Audigy2::read_direct16(uint32_t offset)
{
    if (io_base == 0) return 0;
    return inw((uint16_t)(io_base + offset));
}

void Audigy2::write_direct8(uint32_t offset, uint8_t value)
{
    if (io_base == 0) return;
    outb((uint16_t)(io_base + offset), value);
}

uint8_t Audigy2::read_direct8(uint32_t offset)
{
    if (io_base == 0) return 0;
    return inb((uint16_t)(io_base + offset));
}

/* snd_emu10k1_ptr_write / read: PTR = (adres << 16) | kanal, potem DATA. */
void Audigy2::write_reg(uint32_t reg, uint32_t ch, uint32_t value)
{
    if (io_base == 0) return;
    uint32_t ptr_val = ((reg << PTR_ADDRESS_SHIFT) & A_PTR_ADDRESS_MASK) | (ch & PTR_CHANNELNUM_MASK);
    outl((uint16_t)(io_base + PTR), ptr_val);
    outl((uint16_t)(io_base + DATA), value);
}

uint32_t Audigy2::read_reg(uint32_t reg, uint32_t ch)
{
    if (io_base == 0) return 0;
    uint32_t ptr_val = ((reg << PTR_ADDRESS_SHIFT) & A_PTR_ADDRESS_MASK) | (ch & PTR_CHANNELNUM_MASK);
    outl((uint16_t)(io_base + PTR), ptr_val);
    return inl((uint16_t)(io_base + DATA));
}

void Audigy2::write_dsp(uint32_t addr, uint32_t value)
{
    write_reg(addr, 0, value);
}

uint32_t Audigy2::read_dsp(uint32_t addr)
{
    return read_reg(addr, 0);
}

void Audigy2::ac97_write(uint8_t reg, uint16_t val)
{
    if (io_base == 0) return;
    outb((uint16_t)(io_base + AC97ADDRESS), (uint8_t)(reg & 0x7F));
    outw((uint16_t)(io_base + AC97DATA), val);
}

uint16_t Audigy2::ac97_read(uint8_t reg)
{
    if (io_base == 0) return 0;
    outb((uint16_t)(io_base + AC97ADDRESS), (uint8_t)(reg | AC97ADDRESS_READY));
    return inw((uint16_t)(io_base + AC97DATA));
}

/* ------------------------------------------------------------------------ */
/* Program DSP FX8010 (wersja Audigy z emufx.c, bez kontrolek ALSA)         */
/* ------------------------------------------------------------------------ */

/* lo = (X << 12) | Y, hi = (op << 24) | (R << 12) | A - jak snd_emu10k1_audigy_write_op */
static void dsp_op(uint32_t op, uint32_t r, uint32_t a, uint32_t x, uint32_t y)
{
    if (g_dsp_ptr >= DSP_INSTR_COUNT) return;
    g_dsp_code[g_dsp_ptr * 2U]      = ((x & 0x7FFU) << 12) | (y & 0x7FFU);
    g_dsp_code[g_dsp_ptr * 2U + 1U] = ((op & 0x0FU) << 24) | ((r & 0x7FFU) << 12) | (a & 0x7FFU);
    g_dsp_ptr++;
}

static uint32_t ctl_raw_volume(int v)
{
    /* NEG_TABLE100: 100 -> 0x80000000 (100%), inaczej -db_table[v] */
    if (v >= 100) return 0x80000000U;
    return (uint32_t)(-(int32_t)db_table[v]);
}

static void dsp_build_default(void)
{
    uint32_t i, z;

    g_dsp_ptr = 0;
    for (i = 0; i < DSP_INSTR_COUNT * 2U; i++) g_dsp_code[i] = 0;
    for (i = 0; i < DSP_GPR_COUNT; i++) g_dsp_gpr[i] = 0;

    g_dsp_gpr[G_SHIFT16] = 0x00008000U;

    /* Domyslne wartosci kontrolek: glosnosc 100%, tone 20 (plasko), switch 0. */
    for (i = 0; i < 2; i++) {
        g_dsp_gpr[G_V_PCMFRONT + i] = GPR_FULL;
        g_dsp_gpr[G_V_PCMREAR + i]  = GPR_FULL;
        g_dsp_gpr[G_V_PCMSIDE + i]  = GPR_FULL;
        g_dsp_gpr[G_V_WAVE + i]     = GPR_FULL;
        g_dsp_gpr[G_V_SYNTH + i]    = GPR_FULL;
        g_dsp_gpr[G_V_FRONT + i]    = GPR_FULL;
        g_dsp_gpr[G_V_SURR + i]     = GPR_FULL;
        g_dsp_gpr[G_V_SIDE + i]     = GPR_FULL;
    }
    g_dsp_gpr[G_V_PCMCENTER] = GPR_FULL;
    g_dsp_gpr[G_V_PCMLFE]    = GPR_FULL;
    g_dsp_gpr[G_V_CENTER]    = GPR_FULL;
    g_dsp_gpr[G_V_LFE]       = GPR_FULL;
    g_dsp_gpr[G_V_MASTER]    = GPR_FULL;
    /* G_V_WAVECAP, G_V_SYNTHCAP = 0 (przechwytywanie wyciszone) */

    for (z = 0; z < 5; z++) {
        for (i = 0; i < 2; i++) {
            g_dsp_gpr[G_BASS + z * 2 + i]   = bass_table[TONE_DEFAULT][z];
            g_dsp_gpr[G_TREBLE + z * 2 + i] = treble_table[TONE_DEFAULT][z];
        }
    }

    /* Etap 1: magistrale PCM -> kanaly wyjsciowe. */
    dsp_op(iMAC1, A_GPR(G_PB + 0), A_C_00000000, A_GPR(G_V_PCMFRONT),     A_FXBUS(FXBUS_PCM_LEFT_FRONT));
    dsp_op(iMAC1, A_GPR(G_PB + 1), A_C_00000000, A_GPR(G_V_PCMFRONT + 1), A_FXBUS(FXBUS_PCM_RIGHT_FRONT));
    dsp_op(iMAC1, A_GPR(G_PB + 2), A_C_00000000, A_GPR(G_V_PCMREAR),      A_FXBUS(FXBUS_PCM_LEFT_REAR));
    dsp_op(iMAC1, A_GPR(G_PB + 3), A_C_00000000, A_GPR(G_V_PCMREAR + 1),  A_FXBUS(FXBUS_PCM_RIGHT_REAR));
    dsp_op(iMAC1, A_GPR(G_PB + 4), A_C_00000000, A_GPR(G_V_PCMCENTER),    A_FXBUS(FXBUS_PCM_CENTER));
    dsp_op(iMAC1, A_GPR(G_PB + 5), A_C_00000000, A_GPR(G_V_PCMLFE),       A_FXBUS(FXBUS_PCM_LFE));
    dsp_op(iMAC1, A_GPR(G_PB + 6), A_C_00000000, A_GPR(G_V_PCMSIDE),      A_FXBUS(FXBUS_PCM_LEFT_SIDE));
    dsp_op(iMAC1, A_GPR(G_PB + 7), A_C_00000000, A_GPR(G_V_PCMSIDE + 1),  A_FXBUS(FXBUS_PCM_RIGHT_SIDE));

    /* Etap 2: miks stereo (wave + synth). */
    dsp_op(iMAC1, A_GPR(G_SM),     A_C_00000000, A_GPR(G_V_WAVE),      A_FXBUS(FXBUS_PCM_LEFT));
    dsp_op(iMAC1, A_GPR(G_SM + 1), A_C_00000000, A_GPR(G_V_WAVE + 1),  A_FXBUS(FXBUS_PCM_RIGHT));
    dsp_op(iMAC1, A_GPR(G_SM),     A_GPR(G_SM),     A_GPR(G_V_SYNTH),     A_FXBUS(FXBUS_MIDI_LEFT));
    dsp_op(iMAC1, A_GPR(G_SM + 1), A_GPR(G_SM + 1), A_GPR(G_V_SYNTH + 1), A_FXBUS(FXBUS_MIDI_RIGHT));

    /* Etap 3: podwojenie (jak w emufx.c). */
    for (z = 0; z < 10; z++)
        dsp_op(iACC3, A_GPR(G_PB + z), A_GPR(G_PB + z), A_GPR(G_PB + z), A_C_00000000);

    /* Etap 4: miks stereo na kanaly wyjsciowe. */
    dsp_op(iMAC1, A_GPR(G_PB + 0), A_GPR(G_PB + 0), A_GPR(G_V_FRONT),     A_GPR(G_SM));
    dsp_op(iMAC1, A_GPR(G_PB + 1), A_GPR(G_PB + 1), A_GPR(G_V_FRONT + 1), A_GPR(G_SM + 1));
    dsp_op(iMAC1, A_GPR(G_PB + 2), A_GPR(G_PB + 2), A_GPR(G_V_SURR),     A_GPR(G_SM));
    dsp_op(iMAC1, A_GPR(G_PB + 3), A_GPR(G_PB + 3), A_GPR(G_V_SURR + 1), A_GPR(G_SM + 1));
    dsp_op(iMAC1, A_GPR(G_PB + 6), A_GPR(G_PB + 6), A_GPR(G_V_SIDE),     A_GPR(G_SM));
    dsp_op(iMAC1, A_GPR(G_PB + 7), A_GPR(G_PB + 7), A_GPR(G_V_SIDE + 1), A_GPR(G_SM + 1));
    dsp_op(iINTERP, A_GPR(G_TMP), A_GPR(G_SM), A_C_40000000, A_GPR(G_SM + 1));
    dsp_op(iMAC1, A_GPR(G_PB + 4), A_GPR(G_PB + 4), A_GPR(G_V_CENTER), A_GPR(G_TMP));
    dsp_op(iMAC1, A_GPR(G_PB + 5), A_GPR(G_PB + 5), A_GPR(G_V_LFE),    A_GPR(G_TMP));

    /* Etap 5: TONE CONTROL (blok z _snd_emu10k1_audigy_init_efx). */
    dsp_op(iACC3, A_C_00000000, A_GPR(G_TONE_SW), A_C_00000000, A_C_00000000);
    {
        uint32_t skip_at;
        uint32_t zz, j, k, l, d;

        dsp_op(iSKIP, A_GPR_COND, A_GPR_COND, A_C_00000008, A_GPR(G_TONE_CNT));
        skip_at = g_dsp_ptr;

        for (zz = 0; zz < 4; zz++) {              /* front / rear / center-lfe / side */
            for (j = 0; j < 2; j++) {             /* lewy / prawy */
                k = G_BASS_TMP + zz * 8 + j * 4;
                l = G_TREBLE_TMP + zz * 8 + j * 4;
                d = G_PB + zz * 2 + j;

                dsp_op(iMAC0,   A_C_00000000, A_C_00000000, A_GPR(d),      A_GPR(G_BASS + 0 + j));
                dsp_op(iMACMV,  A_GPR(k + 1), A_GPR(k),     A_GPR(k + 1),  A_GPR(G_BASS + 4 + j));
                dsp_op(iMACMV,  A_GPR(k),     A_GPR(d),     A_GPR(k),      A_GPR(G_BASS + 2 + j));
                dsp_op(iMACMV,  A_GPR(k + 3), A_GPR(k + 2), A_GPR(k + 3),  A_GPR(G_BASS + 8 + j));
                dsp_op(iMAC0,   A_GPR(k + 2), A_GPR_ACCU,   A_GPR(k + 2),  A_GPR(G_BASS + 6 + j));
                dsp_op(iACC3,   A_GPR(k + 2), A_GPR(k + 2), A_GPR(k + 2),  A_C_00000000);

                dsp_op(iMAC0,    A_C_00000000, A_C_00000000, A_GPR(k + 2), A_GPR(G_TREBLE + 0 + j));
                dsp_op(iMACMV,   A_GPR(l + 1), A_GPR(l),     A_GPR(l + 1), A_GPR(G_TREBLE + 4 + j));
                dsp_op(iMACMV,   A_GPR(l),     A_GPR(k + 2), A_GPR(l),     A_GPR(G_TREBLE + 2 + j));
                dsp_op(iMACMV,   A_GPR(l + 3), A_GPR(l + 2), A_GPR(l + 3), A_GPR(G_TREBLE + 8 + j));
                dsp_op(iMAC0,    A_GPR(l + 2), A_GPR_ACCU,   A_GPR(l + 2), A_GPR(G_TREBLE + 6 + j));
                dsp_op(iMACINT0, A_GPR(l + 2), A_C_00000000, A_GPR(l + 2), A_C_00000010);

                dsp_op(iACC3, A_GPR(d), A_GPR(l + 2), A_C_00000000, A_C_00000000);

                if (zz == 2) break;               /* srodek/LFE: tylko kanal lewy */
            }
        }
        g_dsp_gpr[G_TONE_CNT] = g_dsp_ptr - skip_at;
    }

    /* Etap 6: glosnosc glowna. */
    for (z = 0; z < 8; z++)
        dsp_op(iMAC1, A_GPR(G_PB + z), A_C_00000000, A_GPR(G_V_MASTER), A_GPR(G_PB + z));

    /* Etap 7: wyjscia analogowe. */
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_AFRONT_L), A_C_00000000, A_C_00000000, A_GPR(G_PB + 0));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_AFRONT_R), A_C_00000000, A_C_00000000, A_GPR(G_PB + 1));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_AREAR_L),  A_C_00000000, A_C_00000000, A_GPR(G_PB + 2));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_AREAR_R),  A_C_00000000, A_C_00000000, A_GPR(G_PB + 3));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_ACENTER),  A_C_00000000, A_C_00000000, A_GPR(G_PB + 4));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_ALFE),     A_C_00000000, A_C_00000000, A_GPR(G_PB + 5));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_ASIDE_L),  A_C_00000000, A_C_00000000, A_GPR(G_PB + 6));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_ASIDE_R),  A_C_00000000, A_C_00000000, A_GPR(G_PB + 7));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_HEADPHONE_L), A_C_00000000, A_C_00000000, A_GPR(G_PB + 0));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_HEADPHONE_R), A_C_00000000, A_C_00000000, A_GPR(G_PB + 1));

    /* Etap 8: wyjscia cyfrowe (bez bloku SPDIF Optical Raw). */
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_FRONT_L), A_C_00000000, A_C_00000000, A_GPR(G_PB + 0));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_FRONT_R), A_C_00000000, A_C_00000000, A_GPR(G_PB + 1));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_REAR_L),  A_C_00000000, A_C_00000000, A_GPR(G_PB + 2));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_REAR_R),  A_C_00000000, A_C_00000000, A_GPR(G_PB + 3));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_CENTER),  A_C_00000000, A_C_00000000, A_GPR(G_PB + 4));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_LFE),     A_C_00000000, A_C_00000000, A_GPR(G_PB + 5));

    /* Etap 9: przechwytywanie ADC (wyciszone) i 16 wejsc EXTIN do FXBUS2. */
    dsp_op(iMAC1, A_GPR(G_CAP),     A_C_00000000, A_GPR(G_V_WAVECAP),      A_FXBUS(FXBUS_PCM_LEFT));
    dsp_op(iMAC1, A_GPR(G_CAP + 1), A_C_00000000, A_GPR(G_V_WAVECAP + 1),  A_FXBUS(FXBUS_PCM_RIGHT));
    dsp_op(iMAC1, A_GPR(G_CAP),     A_GPR(G_CAP),     A_GPR(G_V_SYNTHCAP),     A_FXBUS(FXBUS_MIDI_LEFT));
    dsp_op(iMAC1, A_GPR(G_CAP + 1), A_GPR(G_CAP + 1), A_GPR(G_V_SYNTHCAP + 1), A_FXBUS(FXBUS_MIDI_RIGHT));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_ADC_CAP_L), A_C_00000000, A_C_00000000, A_GPR(G_CAP));
    dsp_op(iACC3, A_EXTOUT(A_EXTOUT_ADC_CAP_R), A_C_00000000, A_C_00000000, A_GPR(G_CAP + 1));
    for (z = 0; z < 16; z++)
        dsp_op(iACC3, A_FXBUS2(z), A_C_00000000, A_C_00000000, A_EXTIN(z));

    /* Wypelnienie reszty pamieci instrukcji (jak w emufx.c). */
    while (g_dsp_ptr < DSP_INSTR_COUNT)
        dsp_op(iSKIP, 0xC0, 0xC0, 0xCF, 0xC0);
}

/* snd_emu10k1_icode_poke + start: stop, GPR, TRAM (zero), kod, start. */
static void dsp_load(Audigy2 *self)
{
    uint32_t i;

    dsp_build_default();

    self->write_reg(A_DBG, 0, A_DBG_SINGLE_STEP);

    for (i = 0; i < DSP_GPR_COUNT; i++)
        self->write_reg(A_FXGPREGBASE + i, 0, g_dsp_gpr[i]);

    for (i = 0; i < 0x100; i++) {
        self->write_reg(TANKMEMDATAREGBASE + i, 0, 0);
        self->write_reg(TANKMEMADDRREGBASE + i, 0, 0);
        self->write_reg(A_TANKMEMCTLREGBASE + i, 0, 0);
    }

    for (i = 0; i < DSP_INSTR_COUNT * 2U; i++)
        self->write_reg(A_MICROCODEBASE + i, 0, g_dsp_code[i]);

    self->write_reg(A_DBG, 0, 0);
}

/* ------------------------------------------------------------------------ */
/* Kontrolki - API                                                          */
/* ------------------------------------------------------------------------ */

int Audigy2::set_control(uint32_t ctl, uint32_t channel, int value)
{
    if (ctl >= AUDIGY_CTL_COUNT) return -1;
    const struct ctl_desc *d = &g_ctl_desc[ctl];
    if (channel >= d->channels) return -1;
    if (value < d->min) value = d->min;
    if (value > d->max) value = d->max;
    g_ctl_value[ctl][channel] = value;

    if (!io_base) return 0;

    switch (d->kind) {
    case CTL_VOLUME:
        write_reg(A_FXGPREGBASE + d->gpr + channel, 0, ctl_raw_volume(value));
        break;
    case CTL_BASS:
        for (uint32_t z = 0; z < 5; z++)
            write_reg(A_FXGPREGBASE + G_BASS + z * 2 + channel, 0, bass_table[value][z]);
        break;
    case CTL_TREBLE:
        for (uint32_t z = 0; z < 5; z++)
            write_reg(A_FXGPREGBASE + G_TREBLE + z * 2 + channel, 0, treble_table[value][z]);
        break;
    case CTL_SWITCH:
        write_reg(A_FXGPREGBASE + G_TONE_SW, 0, value ? 1U : 0U);
        break;
    }
    return 0;
}

int Audigy2::get_control(uint32_t ctl, uint32_t channel)
{
    if (ctl >= AUDIGY_CTL_COUNT) return -1;
    if (channel >= g_ctl_desc[ctl].channels) return -1;
    return g_ctl_value[ctl][channel];
}

const char *Audigy2::control_name(uint32_t ctl)
{
    if (ctl >= AUDIGY_CTL_COUNT) return 0;
    return g_ctl_desc[ctl].name;
}

uint32_t Audigy2::control_channels(uint32_t ctl)
{
    if (ctl >= AUDIGY_CTL_COUNT) return 0;
    return g_ctl_desc[ctl].channels;
}

/* ------------------------------------------------------------------------ */
/* TRAM                                                                     */
/* ------------------------------------------------------------------------ */

/* Rozmiar -> TCBS: 16K<<n, n = 0..4 (256K). */
int Audigy2::tram_setup(uint32_t size_bytes)
{
    uint32_t tcbs = TCBS_BUFFSIZE_16K;
    uint32_t tcb = 0;

    if (size_bytes > TRAM_MAX_BYTES) return -1;

    if (size_bytes > 0) {
        uint32_t limit = 16U * 1024U;
        tcbs = 0;
        while (size_bytes > limit && tcbs < TCBS_BUFFSIZE_256K) {
            limit <<= 1;
            tcbs++;
        }
        tcb = (uint32_t)(unsigned long)g_tram_mem & TCB_MASK;
    }

    if (!io_base) return -1;

    write_direct32(HCFG, read_direct32(HCFG) | HCFG_LOCKTANKCACHE);
    write_reg(TCB, 0, 0);
    write_reg(TCBS, 0, TCBS_BUFFSIZE_16K);
    if (size_bytes > 0) {
        for (uint32_t i = 0; i < TRAM_MAX_BYTES / 4; i++) g_tram_mem[i] = 0;
        write_reg(TCB, 0, tcb);
        write_reg(TCBS, 0, tcbs);
    }
    write_direct32(HCFG, read_direct32(HCFG) & ~HCFG_LOCKTANKCACHE);

    g_tram_bytes = size_bytes;
    return 0;
}

/* Wpis TRAM: index 0..255 (0..0xbf wewnetrzne, 0xc0..0xff zewnetrzne). */
int Audigy2::tram_poke(uint32_t index, uint32_t data, uint32_t addr)
{
    if (index >= 0x100 || !io_base) return -1;
    write_reg(TANKMEMDATAREGBASE + index, 0, data);
    write_reg(TANKMEMADDRREGBASE + index, 0, addr << 12);
    write_reg(A_TANKMEMCTLREGBASE + index, 0, addr >> 20);
    return 0;
}

int Audigy2::tram_peek(uint32_t index, uint32_t *data, uint32_t *addr)
{
    if (index >= 0x100 || !io_base || !data || !addr) return -1;
    *data = read_reg(TANKMEMDATAREGBASE + index, 0);
    uint32_t a = read_reg(TANKMEMADDRREGBASE + index, 0) >> 12;
    a |= read_reg(A_TANKMEMCTLREGBASE + index, 0) << 20;
    *addr = a;
    return 0;
}

/* ------------------------------------------------------------------------ */

void Audigy2::init(void)
{
    if (initialized) return;

    g_instance = this;

    /* 1. Wykrycie karty. */
    const struct audigy_chip_entry *chip = 0;
    uint8_t found = 0;
    for (uint16_t bus = 0; bus < 256 && !found; bus++) {
        for (uint8_t slot = 0; slot < 32 && !found; slot++) {
            uint32_t id0 = pci_read32((uint8_t)bus, slot, 0, 0x00);
            if ((id0 & 0xFFFFU) == 0xFFFFU) continue;
            uint8_t max_func = ((pci_read32((uint8_t)bus, slot, 0, 0x0C) >> 16) & 0x80U) ? 8 : 1;
            for (uint8_t func = 0; func < max_func && !found; func++) {
                uint32_t id = pci_read32((uint8_t)bus, slot, func, 0x00);
                if ((id & 0xFFFFU) == 0xFFFFU) continue;
                if (!probe((uint16_t)id, (uint16_t)(id >> 16))) continue;

                uint32_t bar0 = pci_read32((uint8_t)bus, slot, func, 0x10);
                if (bar0 == 0 || bar0 == 0xFFFFFFFFU || (bar0 & 1U) == 0U) continue;

                uint32_t subsys = pci_read32((uint8_t)bus, slot, func, 0x2C);
                uint8_t revision = (uint8_t)pci_read32((uint8_t)bus, slot, func, 0x08);

                chip = audigy_find_chip((uint16_t)(id >> 16), subsys, revision);
                if (!chip) continue;

                pci_seg = 0;
                pci_bus = bus;
                pci_dev = slot;
                pci_func = func;
                io_base = bar0 & 0xFFFCU;
                g_revision = revision;

                uint32_t cmd = pci_read32((uint8_t)bus, slot, func, 0x04);
                pci_write32((uint8_t)bus, slot, func, 0x04, (cmd & 0xFFFFU) | 0x0005U);
                found = 1;
            }
        }
    }

    if (!found || !chip->supported) {
        io_base = 0;
        return;
    }

    g_ca0102 = chip->ca0102;
    g_ca0108 = chip->ca0108;
    g_ca0151 = chip->ca0151;

    /* 2. Wstepna konfiguracja. */
    write_direct32(HCFG, HCFG_LOCKSOUNDCACHE | HCFG_LOCKTANKCACHE | HCFG_MUTEBUTTONENABLE);
    write_direct32(INTE, 0x00000000U);

    /* 3. Czyszczenie buforow nagrywania i przerwan kanalow. */
    write_reg(MICBS, 0, 0);
    write_reg(FXBS, 0, 0);
    write_reg(ADCBS, 0, 0);
    write_reg(CLIEL, 0, 0);
    write_reg(CLIEH, 0, 0);
    write_reg(SOLEL, 0, 0);
    write_reg(SOLEH, 0, 0);

    /* 4. Audigy: bypass SPDIF i sloty AC'97. */
    write_reg(SPBYPASS, 0, 0x00000F00U);
    write_reg(AC97SLOT, 0, 0x10U | 0x20U);

    /* 5. Glosy (snd_emu10k1_voice_init). */
    for (uint32_t ch = 0; ch < 64; ch++) {
        write_reg(DCYSUSV, ch, 0);
        write_reg(IP, ch, 0);
        write_reg(VTFT, ch, 0xFFFFU);
        write_reg(CVCF, ch, 0xFFFFU);
        write_reg(CCCA, ch, 0);
        write_reg(Z1, ch, 0);
        write_reg(Z2, ch, 0);
        write_reg(FXRT, ch, FXRT_DEFAULT);
        write_reg(ATKHLDM, ch, 0);
        write_reg(DCYSUSM, ch, 0);
        write_reg(IFATN, ch, 0xFFFFU);
        write_reg(PEFE, ch, 0);
        write_reg(FMMOD, ch, 0);
        write_reg(TREMFRQ, ch, 24);
        write_reg(ATKHLDV, ch, 0);
        write_reg(ENVVOL, ch, 0);
        write_reg(ENVVAL, ch, 0);
        write_reg(A_CSBA, ch, 0);
        write_reg(A_CSDC, ch, 0);
        write_reg(A_CSFE, ch, 0);
        write_reg(A_CSHG, ch, 0);
        write_reg(A_FXRT1, ch, A_FXRT1_DEFAULT);
        write_reg(A_FXRT2, ch, A_FXRT2_DEFAULT);
        write_reg(A_SENDAMOUNTS, ch, 0);
    }

    /* 6. SPDIF. */
    uint32_t spdif_bits = 0x02000000U | 0x00100000U | 0x00008000U | 0x00001200U | 0x00000004U;
    write_reg(SPCS0, 0, spdif_bits);
    write_reg(SPCS1, 0, spdif_bits);
    write_reg(SPCS2, 0, spdif_bits);

    /* 7. Bufory DMA, PTB (silent page + bufor odtwarzania), TCB/TCBS. */
    dma_alloc(&playback_buf, PCM_BUF_BYTES);
    dma_alloc(&capture_buf, PCM_BUF_BYTES);
    {
        uint32_t silent_pa = (uint32_t)(unsigned long)g_silent_page;
        uint32_t buf_pa = (uint32_t)(unsigned long)g_playback_mem;
        for (uint32_t i = 0; i < AUDIGY_MAXPAGES; i++) g_ptb[i] = silent_pa | i;
        for (uint32_t i = 0; i < PCM_BUF_BYTES / EMUPAGESIZE; i++)
            g_ptb[i] = (buf_pa + i * EMUPAGESIZE) | i;
    }
    write_reg(PTB, 0, (uint32_t)(unsigned long)g_ptb & MAP_PTE_MASK0);
    write_reg(TCB, 0, 0);
    write_reg(TCBS, 0, TCBS_BUFFSIZE_256K);

    /* 8. Wartosci kontrolek do stanu programowego, potem program DSP. */
    for (uint32_t c = 0; c < AUDIGY_CTL_COUNT; c++)
        for (uint32_t ch = 0; ch < 2; ch++)
            g_ctl_value[c][ch] = (g_ctl_desc[c].kind == CTL_VOLUME) ? 100
                               : (g_ctl_desc[c].kind == CTL_BASS || g_ctl_desc[c].kind == CTL_TREBLE) ? TONE_DEFAULT
                               : 0;
    dsp_load(this);

    /* 9. AC'97. */
    ac97_write(0x00, 0x0000);
    set_master_volume(master_vol);

    /* 10. HCFG: audio wlaczone. */
    uint32_t hcfg = HCFG_AUDIOENABLE | HCFG_AUTOMUTE | HCFG_JOYENABLE;
    if (g_revision == 4) hcfg |= HCFG_AC3ENABLE_CDSPDIF | HCFG_AC3ENABLE_GPSPDIF;
    write_direct32(HCFG, hcfg);

    /* 11. A_IOCFG: wyjscie analogowe. */
    uint16_t iocfg = read_direct16(A_GPIO);
    iocfg &= (uint16_t)~A_IOCFG_ANALOG_MASK;
    if (g_ca0151)      iocfg |= A_IOCFG_GPOUT_CA0151;
    else if (g_ca0108) iocfg |= A_IOCFG_GPOUT_CA0108;
    else               iocfg |= A_IOCFG_DISABLE_AC97_FRONT;
    write_direct16(A_GPIO, iocfg);

    /* 12. Przerwania. */
    write_direct32(IPR, 0xFFFFFFFFU);
    write_direct32(INTE, INTE_PCIERRORENABLE);

    initialized = 1;
}

void Audigy2::deinit(void)
{
    if (!initialized) return;
    pcm_close();
    write_direct32(INTE, 0x00000000U);
    write_direct32(HCFG, HCFG_LOCKSOUNDCACHE | HCFG_LOCKTANKCACHE | HCFG_MUTEBUTTONENABLE);
    dma_free(&playback_buf);
    dma_free(&capture_buf);
    initialized = 0;
    io_base = 0;
}

void Audigy2::irq_handler(void)
{
    if (!initialized) return;
    uint32_t status = read_direct32(IPR);
    if (status != 0) {
        write_direct32(IPR, status);
    }
}

void Audigy2::mixer_init(void)
{
    set_master_volume(master_vol);
}

void Audigy2::spdif_init(void)
{
}

void Audigy2::efx_init(void)
{
    eax_enabled = 0;
}

void Audigy2::spatial_mix_update(void)
{
}

void Audigy2::dma_alloc(PcmBuffer* buf, uint32_t size)
{
    if (size > PCM_BUF_BYTES) size = PCM_BUF_BYTES;
    buf->size = size;
    buf->pos = 0;
    buf->period = size / 4;
    buf->dma_addr = (buf == &playback_buf) ? (void *)g_playback_mem : (void *)g_capture_mem;
}

void Audigy2::dma_free(PcmBuffer* buf)
{
    buf->dma_addr = 0;
    buf->size = 0;
    buf->pos = 0;
    buf->period = 0;
}

void Audigy2::dma_start_playback(PcmBuffer* buf)
{
    if (!buf->dma_addr || buf->size == 0) return;

    uint32_t ch = 0;
    uint32_t end_addr = (buf->size / 2U) - 1U;
    uint32_t pitch = PITCH_48000;
    uint32_t send_a = 0xFFU;
    uint32_t send_b = 0x00U;
    uint32_t silent_map = ((uint32_t)(unsigned long)g_silent_page & MAP_PTE_MASK0) | MAP_PTI_MASK0;

    write_reg(MAPA, ch, silent_map);
    write_reg(MAPB, ch, silent_map);
    write_reg(MAPA, ch + 1, silent_map);
    write_reg(MAPB, ch + 1, silent_map);

    write_reg(Z1, ch, 0);
    write_reg(Z2, ch, 0);
    write_reg(Z1, ch + 1, 0);
    write_reg(Z2, ch + 1, 0);

    write_reg(PTRX, ch, (pitch << PTRX_PITCHTARGET_SHIFT) | (send_a << PTRX_FXSENDAMOUNT_A_SHIFT) | send_b);
    write_reg(DSL, ch, end_addr & LOOPADDR_MASK);
    write_reg(PSST, ch, 0);
    write_reg(CCCA, ch, CCCA_INTERPROM_0);
    write_reg(VTFT, ch, 0xFFFFFFFFU);
    write_reg(CVCF, ch, 0xFFFFFFFFU);
    write_reg(IFATN, ch, 0xFF00U);

    write_reg(PTRX, ch + 1, (pitch << PTRX_PITCHTARGET_SHIFT) | (send_a << PTRX_FXSENDAMOUNT_A_SHIFT) | send_b);
    write_reg(VTFT, ch + 1, 0xFFFFFFFFU);
    write_reg(CVCF, ch + 1, 0xFFFFFFFFU);
    write_reg(IFATN, ch + 1, 0xFF00U);

    write_reg(DCYSUSV, ch, DCYSUSV_CHANNELENABLE | DCYSUSV_SUSTAINFULL);
    write_reg(DCYSUSV, ch + 1, DCYSUSV_CHANNELENABLE | DCYSUSV_SUSTAINFULL);

    write_reg(CPF, ch + 1, CPF_STEREO_MASK | (pitch << CPF_CURRENTPITCH_SHIFT));
    write_reg(CPF, ch, CPF_STEREO_MASK | (pitch << CPF_CURRENTPITCH_SHIFT));

    g_playing = 1;
}

void Audigy2::dma_stop_playback(PcmBuffer* buf)
{
    (void)buf;
    uint32_t ch = 0;
    write_reg(DCYSUSV, ch, 0);
    write_reg(DCYSUSV, ch + 1, 0);
    write_reg(VTFT, ch, 0);
    write_reg(VTFT, ch + 1, 0);
    write_reg(CVCF, ch, 0);
    write_reg(CVCF, ch + 1, 0);
    write_reg(CPF, ch, 0);
    write_reg(CPF, ch + 1, 0);
    g_playing = 0;
}

int Audigy2::pcm_open(uint16_t channels, uint32_t rate, uint16_t format)
{
    if (!initialized) return -1;
    if (channels != 2 || rate != 48000 || format != 16) return -1;

    playback_buf.channels = channels;
    playback_buf.rate = rate;
    playback_buf.format = format;
    g_playback_wpos = 0;
    dma_start_playback(&playback_buf);
    return 0;
}

int Audigy2::pcm_write(const void* data, uint32_t bytes)
{
    if (!initialized || !g_playing || !playback_buf.dma_addr) return -1;

    uint32_t cur_samples = read_reg(CCCA, 0) & LOOPADDR_MASK;
    uint32_t read_bytes = cur_samples * 2U;
    uint32_t size = playback_buf.size;

    uint32_t free_bytes;
    if (read_bytes >= g_playback_wpos)
        free_bytes = read_bytes - g_playback_wpos;
    else
        free_bytes = size - g_playback_wpos + read_bytes;
    if (free_bytes > 0) free_bytes -= 1;

    uint32_t copy = bytes < free_bytes ? bytes : free_bytes;
    uint8_t *dst = (uint8_t *)playback_buf.dma_addr;
    const uint8_t *src = (const uint8_t *)data;
    for (uint32_t i = 0; i < copy; i++) {
        dst[g_playback_wpos] = src[i];
        g_playback_wpos++;
        if (g_playback_wpos >= size) g_playback_wpos = 0;
    }
    playback_buf.pos = g_playback_wpos;
    return (int)copy;
}

int Audigy2::pcm_read(void* data, uint32_t bytes)
{
    (void)data; (void)bytes;
    return -1;
}

void Audigy2::pcm_close(void)
{
    dma_stop_playback(&playback_buf);
}

int Audigy2::voice3d_alloc(Voice3D* voice)
{
    for (int i = 0; i < 64; i++) {
        if (!(voice_mask & (1u << i))) {
            voice_mask |= (1u << i);
            voice->voice_id = i;
            voice->active = 1;
            voice->pos_x = 0.0f;
            voice->pos_y = 0.0f;
            voice->pos_z = 0.0f;
            voice->gain = 1.0f;
            voices[i] = *voice;
            return i;
        }
    }
    return -1;
}

void Audigy2::voice3d_free(Voice3D* voice)
{
    voice_mask &= ~(1u << voice->voice_id);
    voice->active = 0;
    voices[voice->voice_id] = *voice;
}

void Audigy2::voice3d_set_position(Voice3D* voice, float x, float y, float z)
{
    voice->pos_x = x;
    voice->pos_y = y;
    voice->pos_z = z;
    voices[voice->voice_id] = *voice;
}

void Audigy2::voice3d_set_velocity(Voice3D* voice, float x, float y, float z)
{
    voice->velocity_x = x;
    voice->velocity_y = y;
    voice->velocity_z = z;
    voices[voice->voice_id] = *voice;
}

void Audigy2::voice3d_set_gain(Voice3D* voice, float gain)
{
    voice->gain = gain;
    voices[voice->voice_id] = *voice;
}

void Audigy2::voice3d_play(Voice3D* voice, const void* buffer, uint32_t size)
{
    (void)buffer; (void)size;
    voice->active = 1;
    voices[voice->voice_id] = *voice;
}

void Audigy2::voice3d_stop(Voice3D* voice)
{
    voice->active = 0;
    voices[voice->voice_id] = *voice;
}

int Audigy2::eax_set_environment(const EaxEnvironment* env)
{
    (void)env;
    return -1;
}

int Audigy2::eax_enable(uint8_t enable)
{
    (void)enable;
    eax_enabled = 0;
    return -1;
}

int Audigy2::eax_set_listener(float x, float y, float z,
                              float fx, float fy, float fz,
                              float ux, float uy, float uz)
{
    (void)x; (void)y; (void)z; (void)fx; (void)fy; (void)fz; (void)ux; (void)uy; (void)uz;
    return -1;
}

/* AC'97 master: 0 = 0 dB, 0x1F = -46.5 dB, bit 15 = mute. */
void Audigy2::set_master_volume(uint8_t percent)
{
    master_vol = percent > 100 ? 100 : percent;
    if (!io_base) return;
    uint16_t att = (uint16_t)(((100u - master_vol) * 31u) / 100u) & 0x1FU;
    uint16_t val = (uint16_t)((att << 8) | att);
    if (master_vol == 0) val |= 0x8000U;
    ac97_write(0x02, val);
}

uint8_t Audigy2::get_master_volume(void)
{
    return master_vol;
}

extern "C" void audigy2_irq(void)
{
    if (Audigy2::g_instance) {
        Audigy2::g_instance->irq_handler();
    }
}