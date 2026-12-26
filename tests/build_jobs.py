#!/usr/bin/env python3
"""Check the low-memory job limit without building a game."""
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class BuildJobsTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='ps2-build-jobs-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.bin = self.root / 'bin'
        self.bin.mkdir()
        scripts = self.root / 'scripts'
        scripts.mkdir()
        for name in ('port.sh', 'configure.sh'):
            shutil.copy(ROOT / 'scripts' / name, scripts / name)
        tools = self.root / 'build' / 'tools'
        tools.mkdir(parents=True)
        for name in ('eerecomp', 'vurecomp'):
            path = tools / name
            path.touch()
            path.chmod(0o755)
        (tools / 'build.ninja').touch()
        (self.root / 'game.chd').touch()
        self.command('sdl2-config', 'exit 0\n')
        self.command('ninja', 'echo "$*" >> "$LOG"\n')
        self.env = dict(os.environ, PATH=str(self.bin) + os.pathsep + os.environ['PATH'],
                        LOG=str(self.root / 'log'))
        self.env.pop('PS2_JOBS', None)

    def command(self, name, body):
        path = self.bin / name
        path.write_text('#!/bin/sh\n' + body)
        path.chmod(0o755)

    def test_port_limits_translator_and_chd_builds(self):
        subprocess.run(['bash', str(self.root / 'scripts/port.sh'), 'game',
                        str(self.root / 'game.chd'), '--native-only'],
                       env=dict(self.env, PS2_JOBS='1'), capture_output=True, text=True)
        log = (self.root / 'log').read_text()
        self.assertIn('-j1 eerecomp vurecomp', log)
        self.assertIn('-j1 chdunpack', log)

    def test_port_rejects_invalid_limit_before_building(self):
        result = subprocess.run(['bash', str(self.root / 'scripts/port.sh'), 'game',
                                 str(self.root / 'game.chd'), '--native-only'],
                                env=dict(self.env, PS2_JOBS='0'), capture_output=True, text=True)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('expected a positive number', result.stderr)
        self.assertFalse((self.root / 'log').exists())

    def test_compiler_retry_keeps_single_job(self):
        self.command('ninja', '''echo "$*" >> "$LOG"
if [ ! -f "$LOG.once" ]; then
  touch "$LOG.once"
  echo 'FAILED: CMakeFiles/ps2game.dir/unit_0001.cpp.o'
  echo 'clang: error: clang frontend command failed'
  exit 1
fi
''')
        script = '. "$1"; py=(python3); ninja_jobs=-j1; ps2_ninja "$2" ps2run'
        result = subprocess.run(['bash', '-c', script, 'test', str(ROOT / 'scripts/build_units.sh'),
                                 str(self.root)], env=dict(self.env, PS2_JOBS='1'),
                                capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        calls = (self.root / 'log').read_text().splitlines()
        self.assertEqual(len(calls), 2)
        self.assertTrue(all('-j1' in call for call in calls), calls)

    def test_renderer_retry_keeps_single_job(self):
        script = '''
. "$1"
runtime_build() {
  echo "$ninja_jobs" >> "$LOG"
  if [ ! -f "$LOG.once" ]; then
    touch "$LOG.once"
    echo Killed > "$1/ninja.log"
    return 1
  fi
}
ninja_jobs=-j1
renderer_build "$2"
'''
        result = subprocess.run(['bash', '-c', script, 'test', str(ROOT / 'scripts/runtime.sh'),
                                 str(self.root)], env=self.env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual((self.root / 'log').read_text().splitlines(), ['-j1', '-j1'])


if __name__ == '__main__':
    unittest.main()
