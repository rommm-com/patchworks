// The page of Patchworks. Files are read here, handed to the WebAssembly core and the result is offered as a download.
// Nothing is sent anywhere: the page makes no request except for its own files and the patches beside it.
(function () {
  'use strict';

  var LABEL = { patch: 0, rom: 1, apply: 2, drop: 3, done: 4, save: 5, patches: 6, noPatches: 7, badList: 8, savePicture: 9 };
  var HEAD_BYTES = 16;
  var SIDE_PATCHES = ['patch.bps', 'patch.ips'];
  var SIDE_PICTURES = ['patch.png', 'patch.jpg'];
  var LIST_FOLDER = 'patches/';
  var LIST_FILE = 'index.json';
  var MARKS = {
    good: 'M9.5 16.6 5.4 12.5 4 13.9l5.5 5.5L20.3 8.6 18.9 7.2z',
    warning: 'M12 3 1.5 21h21L12 3Zm1 14h-2v-2h2v2Zm0-4h-2V9h2v4Z',
    bad: 'M18.3 5.7 12 12l-6.3-6.3L4.3 7.1 10.6 13.4 4.3 19.7l1.4 1.4L12 14.8l6.3 6.3 1.4-1.4-6.3-6.3 6.3-6.3z'
  };

  var core = null;
  var patch = { name: '', bytes: null, sidecar: '', turn: 0, pictures: [] };
  var picture = { name: '', bytes: null };      // one the person has chosen; it goes with the patch of the same name
  var rom = { name: '', bytes: null, turn: 0 };
  var turns = 0;        // files are read side by side; of two for one card the one chosen last counts
  var listed = [];
  var state = null;
  var $ = function (id) { return document.getElementById(id); };

  function languageCode() {
    var list = navigator.languages && navigator.languages.length ? navigator.languages : [navigator.language || 'en'];
    var known = ['de', 'en', 'es', 'fr', 'pt'];
    for (var i = 0; i < list.length; i++) {
      var code = String(list[i]).slice(0, 2).toLowerCase();
      if (known.indexOf(code) >= 0) return code;
    }
    return 'en';
  }

  function text(pointer) { return core.UTF8ToString(pointer); }
  function label(which) { return text(core._pw_label(LABEL[which])); }

  function withBytes(bytes, use) {
    var size = bytes ? bytes.length : 0;
    var pointer = core._malloc(Math.max(size, 1));
    if (size) core.HEAPU8.set(bytes, pointer);
    try { return use(size ? pointer : 0, size); } finally { core._free(pointer); }
  }

  function withText(value, use) {
    var size = core.lengthBytesUTF8 ? core.lengthBytesUTF8(value) + 1 : value.length * 4 + 1;
    var pointer = core._malloc(size);
    core.stringToUTF8(value, pointer, size);
    try { return use(pointer); } finally { core._free(pointer); }
  }

  function inspect() {
    var json = withBytes(patch.bytes, function (patchPointer, patchSize) {
      return withText(patch.sidecar, function (sidecarPointer) {
        return withBytes(rom.bytes, function (romPointer, romSize) {
          return text(core._pw_state(patchPointer, patchSize, sidecarPointer, romPointer, romSize));
        });
      });
    });
    state = JSON.parse(json);
  }

  function showCard(prefix, info, fileName, empty) {
    var card = $(prefix + 'Card');
    card.className = 'card' + (info.present ? ' ' + info.mark : '');
    $(prefix + 'Status').textContent = info.present ? info.text : '';
    $(prefix + 'Detail').textContent = info.present ? fileName : empty;
    $(prefix + 'Advice').textContent = info.present ? info.advice : '';
    var mark = $(prefix + 'Mark');
    mark.innerHTML = '';
    if (info.present) {
      var path = document.createElementNS('http://www.w3.org/2000/svg', 'path');
      path.setAttribute('d', MARKS[info.mark]);
      mark.appendChild(path);
    }
    card.setAttribute('aria-label', label(prefix) + (info.present ? ': ' + fileName + ', ' + info.text : ''));
  }

  function showPackage() {
    var info = state.patch;
    var meta = [info.author, info.version].filter(Boolean).join(' · ');
    var any = info.present && (info.name || meta || info.description || info.preview);
    $('package').hidden = !any;
    $('packageName').textContent = info.name || '';
    $('packageMeta').textContent = meta;
    $('packageText').textContent = info.description || '';
    var image = $('previewImage');
    image.hidden = !(any && info.preview);
    if (!image.hidden) image.src = 'data:image/png;base64,' + info.preview;
  }

  function refresh() {
    inspect();
    var empty = label('drop');
    showCard('patch', state.patch, patch.name, empty);
    showCard('rom', state.rom, rom.name, empty);
    showPackage();
    $('apply').disabled = !state.canApply;
  }

  function sayIn(id, message, kind) {
    var line = $(id);
    line.hidden = !message;
    line.textContent = message;
    line.className = 'message ' + (kind || '');
  }

  function say(message, kind) {
    sayIn('message', message, kind);
  }

  function stem(name) { return name.replace(/\.[^.]*$/, ''); }

  function hidePicture() {
    var link = $('picture');
    if (link.href) URL.revokeObjectURL(link.href);
    link.removeAttribute('href');
    $('pictureImage').removeAttribute('src');
    link.hidden = true;
  }

  // Gives the picture that belongs to the patch, or null.
  function findPicture() {
    if (picture.bytes && stem(picture.name) === stem(patch.name)) return Promise.resolve(picture.bytes);
    return patch.pictures.reduce(function (before, address) {
      return before.then(function (found) {
        if (found) return found;
        return fetchBytes(address).then(function (bytes) { return isPicture(bytes) ? bytes : null; }, function () { return null; });
      });
    }, Promise.resolve(null));
  }

  function offerPicture(bytes, gameName) {
    var name = stem(gameName) + '.' + isPicture(bytes);
    var link = $('picture');
    hidePicture();
    link.href = URL.createObjectURL(new Blob([bytes], { type: isPicture(bytes) === 'png' ? 'image/png' : 'image/jpeg' }));
    link.download = name;
    $('pictureImage').src = link.href;
    $('pictureText').textContent = label('savePicture');
    link.hidden = false;
  }

  function readFile(file, then) {
    var reader = new FileReader();
    reader.onload = function () { then(new Uint8Array(reader.result)); };
    reader.readAsArrayBuffer(file);
  }

  function isPatch(bytes) {
    return withBytes(bytes.subarray(0, HEAD_BYTES), function (pointer, size) { return core._pw_kind(pointer, size) === 1; });
  }

  function isPicture(bytes) {
    return withBytes(bytes, function (pointer, size) { return text(core._pw_picture(pointer, size)); });
  }

  // `pictures` are the addresses where the picture of the patch may be.
  function takePatch(name, bytes, sidecar, turn, pictures) {
    patch = { name: name, bytes: bytes, sidecar: sidecar || '', turn: turn || ++turns, pictures: pictures || [] };
    say('');
    hidePicture();
  }

  function takeRom(name, bytes, turn) {
    rom = { name: name, bytes: bytes, turn: turn };
    say('');
    hidePicture();
  }

  function take(file) {
    var turn = ++turns;
    readFile(file, function (bytes) {
      if (isPicture(bytes)) {
        picture = { name: file.name, bytes: bytes };
        return;
      }
      var asPatch = isPatch(bytes);
      if ((asPatch ? patch : rom).turn > turn) return;
      if (asPatch) {
        var chosen = document.querySelector('#rows input:checked');
        if (chosen) chosen.checked = false;
        takePatch(file.name, bytes, '', turn);
      } else takeRom(file.name, bytes, turn);
      refresh();
    });
  }

  function save(bytes, name) {
    var blob = new Blob([bytes], { type: 'application/octet-stream' });
    var finish = function () { say(label('done') + ': ' + name, 'good'); };
    if (window.showSaveFilePicker) {
      window.showSaveFilePicker({ suggestedName: name }).then(function (handle) {
        return handle.createWritable().then(function (writer) {
          return writer.write(blob).then(function () { return writer.close(); });
        });
      }).then(finish, function (error) { if (error && error.name !== 'AbortError') download(blob, name, finish); });
      return;
    }
    download(blob, name, finish);
  }

  function download(blob, name, finish) {
    var link = document.createElement('a');
    link.href = URL.createObjectURL(blob);
    link.download = name;
    document.body.appendChild(link);
    link.click();
    document.body.removeChild(link);
    setTimeout(function () { URL.revokeObjectURL(link.href); }, 10000);
    finish();
  }

  function apply() {
    var name = withText(patch.name, function (patchName) {
      return withText(rom.name, function (romName) { return text(core._pw_output_name(patchName, romName)); });
    });
    var done = withBytes(patch.bytes, function (patchPointer, patchSize) {
      return withText(patch.sidecar, function (sidecarPointer) {
        return withBytes(rom.bytes, function (romPointer, romSize) {
          return core._pw_apply(patchPointer, patchSize, sidecarPointer, romPointer, romSize) === 1;
        });
      });
    });
    if (!done) {
      say(text(core._pw_result_text()), 'bad');
      return;
    }
    var copy = core.HEAPU8.slice(core._pw_result_data(), core._pw_result_data() + core._pw_result_size());
    core._pw_result_free();
    save(copy, name);
    var made = patch, from = rom;
    findPicture().then(function (bytes) { if (bytes && patch === made && rom === from) offerPicture(bytes, name); });
  }

  function listen(inputId) {
    var input = $(inputId);
    input.onchange = function () {
      Array.prototype.forEach.call(input.files || [], take);
      input.value = '';
    };
  }

  // Some servers answer every address they do not know with the page itself.
  function fetchFile(address, options) {
    return fetch(address, options).then(function (response) {
      var type = response.headers.get('content-type') || '';
      if (!response.ok || type.indexOf('text/html') === 0) throw new Error('none');
      return response;
    });
  }

  function fetchBytes(address, options) {
    return fetchFile(address, options).then(function (response) { return response.arrayBuffer(); }).then(function (buffer) { return new Uint8Array(buffer); });
  }

  function chooseListed(index, scroll) {
    var one = listed[index];
    takePatch(one.file, one.bytes, '', 0, one.picture ? [LIST_FOLDER + one.picture] : []);
    refresh();
    // Where the list stands above, the next step would stay out of sight.
    if (scroll && $('job').offsetLeft === $('rows').offsetLeft) $('job').scrollIntoView({ behavior: matchMedia('(prefers-reduced-motion: reduce)').matches ? 'auto' : 'smooth' });
  }

  function addRow(entry, index) {
    var row = $('rowTemplate').content.firstElementChild.cloneNode(true);
    var input = row.querySelector('input');
    var byHand = false;
    row.querySelector('.name').textContent = entry.file.replace(/\.bps$/i, '');
    row.onpointerdown = function () { byHand = true; };
    row.onkeydown = function () { byHand = false; };
    input.onchange = function () { chooseListed(index, byHand); };
    $('rows').appendChild(row);
    return row;
  }

  function fillRow(row, index, bytes) {
    var info = JSON.parse(withBytes(bytes, function (pointer, size) { return text(core._pw_listed(index, pointer, size)); }));
    row.querySelector('.name').textContent = info.title;
    row.querySelector('.line').textContent = info.line;
    if (info.preview) {
      var image = document.createElement('img');
      image.alt = '';
      image.src = 'data:image/png;base64,' + info.preview;
      row.querySelector('.thumb').replaceChildren(image);
    }
    listed[index].bytes = bytes;
    row.querySelector('input').disabled = info.mark === 'bad';
    row.removeAttribute('aria-busy');
  }

  function showList(source) {
    var entries = JSON.parse(withText(source, function (pointer) { return text(core._pw_list(pointer)); }));
    listed = entries || [];
    $('list').hidden = false;
    $('app').classList.add('listed');
    $('listTitle').textContent = label('patches');
    if (!listed.length) sayIn('listMessage', label(entries ? 'noPatches' : 'badList'), entries ? '' : 'bad');
    listed.forEach(function (entry, index) {
      var row = addRow(entry, index);
      fetchBytes(LIST_FOLDER + entry.address).catch(function () { return null; }).then(function (bytes) {
        fillRow(row, index, bytes);
        var input = row.querySelector('input');
        if (listed.length > 1 || input.disabled || patch.bytes) return;
        input.checked = true;
        chooseListed(index, false);
      });
    });
  }

  function lookForPatches() {
    fetchFile(LIST_FOLDER + LIST_FILE, { cache: 'no-store' }).then(function (response) { return response.text(); }).then(showList, preselect);
  }

  function preselect() {
    var next = function (index) {
      if (index >= SIDE_PATCHES.length) return;
      fetchBytes(SIDE_PATCHES[index], { cache: 'no-store' }).then(function (bytes) {
        if (!isPatch(bytes)) throw new Error('none');
        var done = function (sidecar) { takePatch(SIDE_PATCHES[index], bytes, sidecar, 0, SIDE_PICTURES); refresh(); };
        if (SIDE_PATCHES[index].slice(-4) !== '.ips') return done('');
        return fetch(SIDE_PATCHES[index] + '.info').then(function (response) { return response.ok ? response.text() : ''; }, function () { return ''; }).then(done);
      }).catch(function () { next(index + 1); });
    };
    next(0);
  }

  function wire() {
    listen('patchInput');
    listen('romInput');
    $('patchCard').onclick = function () { $('patchInput').click(); };
    $('romCard').onclick = function () { $('romInput').click(); };
    $('apply').onclick = apply;
    var dragDepth = 0;
    document.addEventListener('dragenter', function (event) { event.preventDefault(); dragDepth++; document.body.classList.add('dragging'); });
    document.addEventListener('dragleave', function () { if (--dragDepth <= 0) { dragDepth = 0; document.body.classList.remove('dragging'); } });
    document.addEventListener('dragover', function (event) { event.preventDefault(); });
    document.addEventListener('drop', function (event) {
      event.preventDefault();
      dragDepth = 0;
      document.body.classList.remove('dragging');
      var files = event.dataTransfer ? event.dataTransfer.files : [];
      for (var i = 0; i < files.length; i++) take(files[i]);
    });
  }

  createPatchwerk().then(function (module) {
    core = module;
    var code = new URLSearchParams(location.search).get('lang') || languageCode();
    withText(code, function (pointer) { core._pw_language(pointer); });
    document.documentElement.lang = code;
    $('patchTitle').textContent = label('patch');
    $('romTitle').textContent = label('rom');
    $('apply').textContent = label('apply');
    wire();
    refresh();
    lookForPatches();
  });
}());
