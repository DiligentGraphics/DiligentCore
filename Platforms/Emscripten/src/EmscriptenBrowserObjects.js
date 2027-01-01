addToLibrary({
    $DiligentBrowserObjects: 'new Map()',
    $DiligentRegisterBrowserObject__deps: ['$DiligentBrowserObjects'],
    $DiligentRegisterBrowserObject: function(object) {
        const id = (DiligentBrowserObjects.nextId || 1) >>> 0;
        if (!id)
            throw new RangeError('Browser object ID overflow');
        DiligentBrowserObjects.nextId = id + 1;
        DiligentBrowserObjects.set(id, object);
        return id;
    },

    ShowBrowserPicker__sig: 'iipppip',
    ShowBrowserPicker__async: 'auto',
    ShowBrowserPicker__deps: ['$DiligentRegisterBrowserObject', '$UTF8ToString'],
    ShowBrowserPicker: async function(type, extensions, description, defaultFileName, option, count) {
        try {
            const options = {};
            if (type !== 1 && extensions) {
                const suffixes = UTF8ToString(extensions).split(';').filter(Boolean);
                if (suffixes.length) {
                    const filter = {accept: {'application/octet-stream': suffixes}};
                    const label = description ? UTF8ToString(description) : '';
                    if (label)
                        filter.description = label;
                    options.types = [filter];
                }
            }

            let selection;
            if (type === 0) {
                options.multiple = !!option;
                selection = await window.showOpenFilePicker(options);
            } else if (type === 1) {
                options.mode = option ? 'readwrite' : 'read';
                selection = [await window.showDirectoryPicker(options)];
            } else {
                const suggestedName = defaultFileName ? UTF8ToString(defaultFileName) : '';
                if (suggestedName)
                    options.suggestedName = suggestedName;
                selection = [await window.showSaveFilePicker(options)];
            }

            if (!selection.length)
                return 0;
            const id = DiligentRegisterBrowserObject(selection);
            {{{ makeSetValue('count', 0, 'selection.length', 'i32') }}};
            return id;
        } catch (error) {
            if (!error || error.name !== 'AbortError')
                console.error('File picker failed:', error);
            return 0;
        }
    },

    GetBrowserPickerEntry__sig: 'iiip',
    GetBrowserPickerEntry__deps: ['$DiligentBrowserObjects', '$DiligentRegisterBrowserObject', '$stringToNewUTF8', 'free'],
    GetBrowserPickerEntry: function(selection, index, name) {
        let namePtr = 0;
        try {
            const handle = DiligentBrowserObjects.get(selection >>> 0)[index >>> 0];
            namePtr = stringToNewUTF8(handle.name);
            if (!namePtr)
                return 0;
            const id = DiligentRegisterBrowserObject(handle);
            {{{ makeSetValue('name', 0, 'namePtr', '*') }}};
            return id;
        } catch {
            if (namePtr)
                _free(namePtr);
            return 0;
        }
    },

    ReleaseBrowserObject__sig: 'vi',
    ReleaseBrowserObject__proxy: 'async',
    ReleaseBrowserObject__deps: ['$DiligentBrowserObjects'],
    ReleaseBrowserObject: function(id) {
        DiligentBrowserObjects.delete(id >>> 0);
    },

    QueryBrowserResource__sig: 'ii',
    QueryBrowserResource__proxy: 'sync',
    QueryBrowserResource__async: 'auto',
    QueryBrowserResource__deps: ['$DiligentBrowserObjects'],
    QueryBrowserResource: async function(id) {
        try {
            const handle = DiligentBrowserObjects.get(id >>> 0);
            if (handle.kind === 'file') {
                await handle.getFile();
                return 1;
            }
            if (handle.kind === 'directory') {
                await handle.values().next();
                return 2;
            }
        } catch {}
        return 0;
    },

    OpenBrowserFile__sig: 'iip',
    OpenBrowserFile__proxy: 'sync',
    OpenBrowserFile__async: 'auto',
    OpenBrowserFile__deps: ['$DiligentBrowserObjects', '$DiligentRegisterBrowserObject'],
    OpenBrowserFile: async function(handle, size) {
        try {
            const file = await DiligentBrowserObjects.get(handle >>> 0).getFile();
            HEAPF64[size >>> 3] = file.size;
            return DiligentRegisterBrowserObject(file);
        } catch {
            return 0;
        }
    },

    OpenBrowserWritable__sig: 'iiidp',
    OpenBrowserWritable__proxy: 'sync',
    OpenBrowserWritable__async: 'auto',
    OpenBrowserWritable__deps: ['$DiligentBrowserObjects', '$DiligentRegisterBrowserObject'],
    OpenBrowserWritable: async function(handle, append, maxSize, size) {
        let stream;
        try {
            const file = DiligentBrowserObjects.get(handle >>> 0);
            stream = await file.createWritable({keepExistingData: !!append, mode: 'exclusive'});
            const length = append ? (await file.getFile()).size : 0;
            if (length > maxSize)
                throw new RangeError('File size exceeds supported range');
            HEAPF64[size >>> 3] = length;
            return DiligentRegisterBrowserObject(stream);
        } catch {
            if (stream) {
                try { await stream.abort(); } catch {}
            }
            return 0;
        }
    },

    ReadBrowserFile__sig: 'iipdddp',
    ReadBrowserFile__proxy: 'sync',
    ReadBrowserFile__async: 'auto',
    ReadBrowserFile__deps: ['$DiligentBrowserObjects'],
    ReadBrowserFile: async function(id, destination, offset, size, chunkSize, bytesRead) {
        const file = DiligentBrowserObjects.get(id >>> 0);
        const start = destination >>> 0;
        let read = 0;
        try {
            while (read < size) {
                const count = Math.min(chunkSize, size - read);
                const data = new Uint8Array(await file.slice(offset + read, offset + read + count).arrayBuffer());
                HEAPU8.set(data, start + read);
                read += data.length;
                if (data.length !== count)
                    break;
            }
            return 1;
        } catch {
            return 0;
        } finally {
            HEAPF64[bytesRead >>> 3] = read;
        }
    },

    WriteBrowserFile__sig: 'iipddd',
    WriteBrowserFile__proxy: 'sync',
    WriteBrowserFile__async: 'auto',
    WriteBrowserFile__deps: ['$DiligentBrowserObjects'],
    WriteBrowserFile: async function(id, source, offset, size, chunkSize) {
        const stream = DiligentBrowserObjects.get(id >>> 0);
        try {
            const start = source >>> 0;
            for (let written = 0; written < size;) {
                const count = Math.min(chunkSize, size - written);
                const data = HEAPU8.slice(start + written, start + written + count);
                await stream.write({type: 'write', position: offset + written, data});
                written += count;
            }
            return 1;
        } catch {
            try { await stream.abort(); } catch {}
            return 0;
        }
    },

    CloseBrowserFile__sig: 'iii',
    CloseBrowserFile__proxy: 'sync',
    CloseBrowserFile__async: 'auto',
    CloseBrowserFile__deps: ['$DiligentBrowserObjects'],
    CloseBrowserFile: async function(stream, commit) {
        try {
            const writable = DiligentBrowserObjects.get(stream >>> 0);
            if (commit)
                await writable.close();
            else
                await writable.abort();
            return 1;
        } catch {
            return 0;
        }
    },

    OpenBrowserDirectory__sig: 'ii',
    OpenBrowserDirectory__proxy: 'sync',
    OpenBrowserDirectory__deps: ['$DiligentBrowserObjects', '$DiligentRegisterBrowserObject'],
    OpenBrowserDirectory: function(directory) {
        try {
            return DiligentRegisterBrowserObject(DiligentBrowserObjects.get(directory >>> 0).values());
        } catch {
            return 0;
        }
    },

    NextBrowserEntry__sig: 'iippp',
    NextBrowserEntry__proxy: 'sync',
    NextBrowserEntry__async: 'auto',
    NextBrowserEntry__deps: ['$DiligentBrowserObjects', '$DiligentRegisterBrowserObject', '$stringToNewUTF8', 'free'],
    NextBrowserEntry: async function(iterator, entry, name, isDirectory) {
        let namePtr = 0;
        try {
            const result = await DiligentBrowserObjects.get(iterator >>> 0).next();
            if (result.done)
                return 0;

            const handle = result.value;
            const directory = handle.kind === 'directory';
            namePtr = stringToNewUTF8(handle.name);
            if (!namePtr)
                return -1;

            HEAPU32[entry >>> 2] = DiligentRegisterBrowserObject(handle);
            {{{ makeSetValue('name', 0, 'namePtr', '*') }}};
            HEAP32[isDirectory >>> 2] = directory ? 1 : 0;
            return 1;
        } catch {
            if (namePtr)
                _free(namePtr);
            return -1;
        }
    }
});
