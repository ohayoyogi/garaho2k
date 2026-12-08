python = find_program('python3')
custom_target('alarm-tone', output: 'alarm.wav',
  input: 'generate-tone.py', command: [python, '@INPUT@', '@OUTPUT@'],
  build_by_default: true, install: true, install_dir: get_option('datadir') / 'bananui')
