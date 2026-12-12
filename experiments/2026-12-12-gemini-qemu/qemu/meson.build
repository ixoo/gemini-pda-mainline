arm_common_ss.add(when: 'CONFIG_GEMINI_PDA', if_true: [files(
  'chips.c',
  'disp.c',
  'gemini.c',
  'i2c.c',
  'lk.c',
  'mali.c',
  'mali-format.c',
  'mali-job.c',
  'mali-shader.c',
  'msdc.c',
  'mtblk.c',
  'mtu3.c',
  'pmic.c',
  'soc.c',
), zlib])
if host_os == 'darwin'
  arm_common_ss.add(when: 'CONFIG_GEMINI_PDA', if_true: [
    files('mali-metal.m'), dependency('appleframeworks', modules: ['Foundation', 'Metal']),
  ])
endif
