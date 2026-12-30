#!/usr/bin/env python3
"""check_recomplauncher.py <folder> <a file that is no disc>: a Linux release's folder as RecompLauncher sets it up.

RecompLauncher never runs an AppImage: it unpacks it and follows the recomplauncher.json at its top. Its prepare step must
start there with the AppImage's own Python and compiler, without the system's, and get as far as reading the disc: "is not
an ISO9660 disc image", not "the build needs gcc". The release workflow runs this on the unpacked AppImage. After
TMB_Recomp's.
"""
import json
import os
import shutil
import subprocess
import sys
import tempfile

# What a system without a compiler still has, as far as kit/python3 needs it.
SYSTEM = ('sh', 'dirname', 'env')


def prepare_command(folder, disc):
    """The Linux prepare command of the folder's recomplauncher.json, as RecompLauncher would start it."""
    with open(os.path.join(folder, 'recomplauncher.json'), encoding='utf-8') as f:
        prepare = json.load(f)['prepare']
    for program in prepare['program']:
        path = os.path.join(folder, program)
        if not program.endswith('.exe') and os.path.isfile(path):
            return [path] + [a.replace('{install}', folder).replace('{input:game}', disc) for a in prepare['args']]
    raise SystemExit('none of %s is in %s' % (prepare['program'], folder))


def main():
    folder, not_a_disc = (os.path.abspath(p) for p in sys.argv[1:3])
    command = prepare_command(folder, not_a_disc)
    with tempfile.TemporaryDirectory() as tools:
        for name in SYSTEM:
            os.symlink(shutil.which(name), os.path.join(tools, name))
        r = subprocess.run(command, cwd=folder, env={'PATH': tools, 'HOME': tools}, stdout=subprocess.PIPE,
                           stderr=subprocess.STDOUT, encoding='utf-8', errors='replace')
    print(r.stdout)
    if r.returncode == 0 or 'the build needs' in r.stdout or 'is not an ISO9660 disc image' not in r.stdout:
        raise SystemExit('the prepare step (%s) did not get as far as the disc' % command[0])
    print('recomplauncher.json: %s runs and reads the disc' % os.path.relpath(command[0], folder))


if __name__ == '__main__':
    main()
