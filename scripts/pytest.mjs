import { spawnSync } from 'node:child_process';
import { homedir } from 'node:os';
import { join } from 'node:path';
const py = join(process.env.THEKA_HOME ?? join(homedir(), '.theka'), 'venv', 'Scripts', 'python.exe');
process.exit(spawnSync(py, ['-m', 'pytest', '-q', ...process.argv.slice(2)], { cwd: 'backend', stdio: 'inherit' }).status ?? 1);
