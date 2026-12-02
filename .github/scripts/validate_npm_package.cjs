'use strict';
const crypto = require('node:crypto');
const fs = require('node:fs');
const path = require('node:path');
const { execFileSync } = require('node:child_process');

const hasOwn = (object, key) =>
  Object.prototype.hasOwnProperty.call(object, key);
const fail = (message) => {
  throw new Error(message);
};

async function main() {
  const expectedName = 'flatbuffers';
  const artifactDir = path.resolve(process.argv[2] || 'npm-artifact');
  const forbiddenManifestKeys = [
    'publishConfig',
    'config',
    '_id',
    '_resolved',
    '_integrity',
    '_from',
    'dist',
  ];

  const trustedManifestBytes = fs.readFileSync('package.json');
  const trustedManifest = JSON.parse(trustedManifestBytes.toString('utf8'));
  const versionPattern =
    /^(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*)(?:-[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?(?:\+[0-9A-Za-z-]+(?:\.[0-9A-Za-z-]+)*)?$/;
  if (trustedManifest.name !== expectedName) {
    fail('trusted package name is not flatbuffers');
  }
  if (!versionPattern.test(trustedManifest.version)) {
    fail('trusted package version is not strict semver');
  }
  for (const key of forbiddenManifestKeys) {
    if (hasOwn(trustedManifest, key)) {
      fail('trusted package manifest contains forbidden ' + key);
    }
  }

  const members = fs.readdirSync(artifactDir, { withFileTypes: true });
  const archives = members.filter(
    (entry) => entry.isFile() && entry.name.endsWith('.tgz'),
  );
  if (members.length !== 1 || archives.length !== 1) {
    fail(
      'expected exactly one regular .tgz, found ' +
        members.length +
        ' entries',
    );
  }
  const expectedFilename =
    expectedName + '-' + trustedManifest.version + '.tgz';
  if (archives[0].name !== expectedFilename) {
    fail('unexpected package filename: ' + archives[0].name);
  }
  const packagePath = path.join(artifactDir, archives[0].name);
  const archiveStats = fs.lstatSync(packagePath);
  if (!archiveStats.isFile() || archiveStats.isSymbolicLink()) {
    fail('package archive is not a regular file');
  }
  if (archiveStats.size > 5 * 1024 * 1024) {
    fail('compressed package exceeds 5 MiB');
  }

  const npmRoot =
    process.platform === 'win32'
      ? path.join(path.dirname(process.execPath), 'node_modules')
      : execFileSync('npm', ['root', '--global'], {
          encoding: 'utf8',
        }).trim();
  const pacote = require(
    path.join(npmRoot, 'npm', 'node_modules', 'pacote'),
  );
  const tar = require(
    path.join(npmRoot, 'npm', 'node_modules', 'tar'),
  );

  const trackedTs = execFileSync(
    'git',
    ['ls-files', '-z', '--', 'ts'],
    { encoding: 'utf8' },
  )
    .split('\0')
    .filter(Boolean)
    .filter((file) => file.endsWith('.ts'));
  const expectedFiles = new Set([
    'LICENSE',
    'README.md',
    'package.json',
    'js/flatbuffers.min.js',
  ]);
  for (const source of trackedTs) {
    if (
      !/^ts\/[A-Za-z0-9._/-]+\.ts$/.test(source) ||
      source.includes('/../')
    ) {
      fail('unsafe trusted TypeScript path: ' + source);
    }
    const stem = source.slice('ts/'.length, -'.ts'.length);
    expectedFiles.add(source);
    expectedFiles.add('js/' + stem + '.js');
    expectedFiles.add('js/' + stem + '.d.ts');
    expectedFiles.add('mjs/' + stem + '.js');
    expectedFiles.add('mjs/' + stem + '.d.ts');
  }

  const seenFiles = new Set();
  const manifestBodies = [];
  let totalUnpackedBytes = 0;
  await tar.t({
    file: packagePath,
    strict: true,
    onentry(entry) {
      // The parser can normalize Windows separators on the entry itself.
      const rawPath = entry.header.path;
      if (
        rawPath.includes('\\') ||
        rawPath !== path.posix.normalize(rawPath) ||
        !rawPath.startsWith('package/') ||
        rawPath.includes('/../') ||
        path.posix.isAbsolute(rawPath)
      ) {
        fail('non-canonical tar path: ' + rawPath);
      }
      if (entry.type !== 'File') {
        fail(
          'non-file tar member: ' +
            rawPath +
            ' (' +
            entry.type +
            ')',
        );
      }
      const relativePath = rawPath.slice('package/'.length);
      if (!relativePath || seenFiles.has(relativePath)) {
        fail('duplicate or empty tar member: ' + rawPath);
      }
      seenFiles.add(relativePath);
      if (!expectedFiles.has(relativePath)) {
        fail('unexpected tar member: ' + relativePath);
      }
      totalUnpackedBytes += entry.size;
      if (totalUnpackedBytes > 10 * 1024 * 1024) {
        fail('unpacked package exceeds 10 MiB');
      }
      if (relativePath === 'package.json') {
        if (entry.size > 1024 * 1024) {
          fail('package manifest exceeds 1 MiB');
        }
        const chunks = [];
        entry.on('data', (chunk) => chunks.push(Buffer.from(chunk)));
        entry.on('end', () => {
          manifestBodies.push(Buffer.concat(chunks));
        });
      }
    },
  });
  const missingFiles = [...expectedFiles].filter(
    (file) => !seenFiles.has(file),
  );
  if (missingFiles.length !== 0) {
    fail('missing tar members: ' + missingFiles.join(', '));
  }
  if (manifestBodies.length !== 1) {
    fail(
      'expected one package manifest, found ' +
        manifestBodies.length,
    );
  }

  const artifactManifestBytes = manifestBodies[0];
  const rawManifest = JSON.parse(
    artifactManifestBytes.toString('utf8'),
  );
  if (
    rawManifest.name !== expectedName ||
    rawManifest.version !== trustedManifest.version
  ) {
    fail('raw artifact package identity mismatch');
  }
  for (const key of forbiddenManifestKeys) {
    if (hasOwn(rawManifest, key)) {
      fail('artifact package manifest contains forbidden ' + key);
    }
  }
  if (!artifactManifestBytes.equals(trustedManifestBytes)) {
    fail('artifact package.json differs from the trusted checkout');
  }

  const npmManifest = await pacote.manifest(packagePath, {
    fullmetadata: true,
    fullReadJson: true,
  });
  if (
    npmManifest.name !== expectedName ||
    npmManifest.version !== trustedManifest.version
  ) {
    fail('npm-parsed package identity mismatch');
  }
  if (hasOwn(npmManifest, 'publishConfig')) {
    fail('npm parser exposed forbidden publishConfig');
  }

  const packageSha = crypto
    .createHash('sha256')
    .update(fs.readFileSync(packagePath))
    .digest('hex');
  fs.appendFileSync(
    process.env.GITHUB_OUTPUT,
    'package-filename=' +
      archives[0].name +
      '\npackage-sha256=' +
      packageSha +
      '\npackage-version=' +
      trustedManifest.version +
      '\n',
  );
  console.log(
    'validated ' +
      expectedName +
      '@' +
      trustedManifest.version +
      ': ' +
      seenFiles.size +
      ' files, sha256 ' +
      packageSha,
  );
}

main().catch((error) => {
  console.error('artifact validation failed: ' + error.message);
  process.exitCode = 1;
});
