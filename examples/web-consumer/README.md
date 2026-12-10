# TypeScript browser consumer

This standalone Vite example installs the packed SDK and runs its public API.
Copy this directory to a scratch location and run:

```sh
npm install --no-save /absolute/path/to/timecode-toolkit-0.1.0.tgz
npm run build
mkdir -p hosted/consumer
cp -R dist/. hosted/consumer/
python3 -m http.server 8000 --directory hosted
```

Open `http://localhost:8000/consumer/` and click **Run LTC round trip**. The
example generates and decodes LTC in an offline audio graph and reports the
decoded frames. It uses no audio devices.
