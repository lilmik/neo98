// SPDX-License-Identifier: GPL-2.0-or-later
package org.neo98.mobile;

import android.icu.lang.UCharacter;
import android.icu.text.Normalizer2;
import android.util.JsonReader;
import android.util.JsonToken;

import org.json.JSONArray;
import org.json.JSONObject;

import java.io.File;
import java.io.IOException;
import java.io.StringReader;
import java.nio.ByteBuffer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.StandardCopyOption;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.Iterator;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.UUID;
import java.util.concurrent.atomic.AtomicBoolean;
import java.util.function.DoubleConsumer;

final class SystemPackage {
    // Foundation's default Codable date is seconds since 2001-01-01 UTC.
    private static final long SWIFT_EPOCH_MS = 978307200000L;
    private static final Normalizer2 NFC = Normalizer2.getNFCInstance();

    static void install(File archive, File systems, AtomicBoolean cancelled,
                        DoubleConsumer progress) throws Exception {
        if (cancelled.get()) throw new java.util.concurrent.CancellationException();
        Files.createDirectories(systems.toPath());
        String id = UUID.randomUUID().toString().toUpperCase(Locale.ROOT);
        String title = archive.getName();
        int extension = title.lastIndexOf('.');
        if (extension > 0) title = title.substring(0, extension);
        nativeInstall(utf8(archive.getAbsolutePath()), utf8(new File(systems, id).getAbsolutePath()),
                      new Codecs(id, title, cancelled, progress));
    }

    static List<Map<String, Object>> list(File systems) {
        Library library = new Library();
        nativeList(utf8(systems.getAbsolutePath()), library);
        return library.sorted;
    }

    private static native void nativeInstall(byte[] archive, byte[] destination, Codecs codecs);
    private static native void nativeList(byte[] root, Library library);

    private static byte[] utf8(String text) {
        return text.getBytes(StandardCharsets.UTF_8);
    }

    private static String decode(byte[] data) throws IOException {
        return StandardCharsets.UTF_8.newDecoder().decode(ByteBuffer.wrap(data)).toString();
    }

    private static JSONObject object(byte[] data) throws Exception {
        try (JsonReader reader = new JsonReader(new StringReader(decode(data)))) {
            Object value = jsonValue(reader, 0);
            if (!(value instanceof JSONObject) || reader.peek() != JsonToken.END_DOCUMENT) {
                throw new IOException("Invalid JSON object");
            }
            return (JSONObject) value;
        }
    }

    private static Object jsonValue(JsonReader reader, int depth) throws Exception {
        if (depth > 256) throw new IOException("JSON nesting too deep");
        switch (reader.peek()) {
            case BEGIN_OBJECT:
                JSONObject object = new JSONObject();
                reader.beginObject();
                while (reader.hasNext()) {
                    String name = reader.nextName();
                    if (object.has(name)) throw new IOException("Duplicate JSON key: " + name);
                    object.put(name, jsonValue(reader, depth + 1));
                }
                reader.endObject();
                return object;
            case BEGIN_ARRAY:
                JSONArray array = new JSONArray();
                reader.beginArray();
                while (reader.hasNext()) array.put(jsonValue(reader, depth + 1));
                reader.endArray();
                return array;
            case STRING: return reader.nextString();
            case BOOLEAN: return reader.nextBoolean();
            case NUMBER:
                String number = reader.nextString();
                try { return Long.valueOf(number); }
                catch (NumberFormatException nonInteger) { return Double.valueOf(number); }
            case NULL:
                reader.nextNull();
                return JSONObject.NULL;
            default: throw new IOException("Invalid JSON value");
        }
    }

    private static long integer(JSONObject json, String name) throws Exception {
        Object value = json.get(name);
        if (value instanceof Integer || value instanceof Long) return ((Number) value).longValue();
        throw new IOException("Invalid integer: " + name);
    }

    private static String string(JSONObject json, String name) throws Exception {
        Object value = json.get(name);
        if (value instanceof String) return (String) value;
        throw new IOException("Invalid string: " + name);
    }

    private static void writeJson(File target, JSONObject record) throws IOException {
        File temporary = File.createTempFile(".neo98-", ".tmp", target.getParentFile());
        try {
            Files.write(temporary.toPath(), utf8(record.toString()));
            Files.move(temporary.toPath(), target.toPath(), StandardCopyOption.ATOMIC_MOVE,
                       StandardCopyOption.REPLACE_EXISTING);
        } finally {
            temporary.delete();
        }
    }

    private static final class Codecs {
        private final String id, title;
        private final AtomicBoolean cancelled;
        private final DoubleConsumer progress;
        private final MessageDigest sha;
        private JSONObject entries;
        private String format, language;
        private long version, bytes;

        Codecs(String id, String title, AtomicBoolean cancelled, DoubleConsumer progress) throws Exception {
            this.id = id;
            this.title = title;
            this.cancelled = cancelled;
            this.progress = progress;
            sha = MessageDigest.getInstance("SHA-256");
        }

        boolean cancelled() {
            return cancelled.get();
        }

        void progress(double value) {
            progress.accept(value);
        }

        byte[] canonical(byte[] path) {
            try {
                return utf8(NFC.normalize(UCharacter.foldCase(NFC.normalize(decode(path)), true)));
            } catch (IOException invalidUtf8) {
                return null;
            }
        }

        void parse(byte[] data, long size) throws Exception {
            JSONObject manifest = object(data);
            format = string(manifest, "format");
            version = integer(manifest, "version");
            language = manifest.isNull("language") ? "" : string(manifest, "language");
            bytes = size;
            entries = manifest.getJSONObject("entries");
            for (Iterator<String> names = entries.keys(); names.hasNext();) {
                if (cancelled()) throw new java.util.concurrent.CancellationException();
                JSONObject entry = entries.getJSONObject(names.next());
                integer(entry, "mtime_ns");
                if (!entry.isNull("readonly") && !(entry.get("readonly") instanceof Boolean)) {
                    throw new IOException("Invalid readonly attribute");
                }
                if (!entry.isNull("sha256")) string(entry, "sha256");
            }
        }

        byte[] format() { return utf8(format); }
        long version() { return version; }
        int count() { return entries.length(); }

        // 8-byte signed timestamp (big endian), readonly byte, 64 digest bytes.
        byte[] metadata(byte[] rawPath) throws Exception {
            JSONObject entry = entries.optJSONObject(decode(rawPath));
            if (entry == null) return null;
            ByteBuffer encoded = ByteBuffer.allocate(73);
            encoded.putLong(integer(entry, "mtime_ns"));
            encoded.put((byte) (entry.optBoolean("readonly") ? 1 : 0));
            if (!entry.isNull("sha256")) {
                byte[] hash = utf8(string(entry, "sha256"));
                if (hash.length == 64) encoded.put(hash);
            }
            return encoded.array();
        }

        void update(byte[] chunk) { sha.update(chunk); }
        byte[] finish() { return sha.digest(); }

        void fail(int status, byte[] detail) throws IOException {
            switch (status) {
                case 2: throw new IOException("请选择 Neo98 导出的系统 ZIP。");
                case 3: throw new IOException("系统包包含重复路径或不安全的文件。");
                case 4: throw new IOException("存储空间不足或无法写入系统包。");
                case 5: throw new IOException("文件校验未通过\n" + decode(detail));
                case 6: throw new IOException("系统包缺少必要文件\n" + decode(detail));
                case 7: throw new java.util.concurrent.CancellationException();
                default: throw new IOException("无法读取 ZIP，请检查文件是否完整。");
            }
        }

        void prepare(byte[] rawStage, byte[] rawJournal) throws Exception {
            File stage = new File(decode(rawStage));
            File marker = new File(stage, "C/.neo98-setup.json");
            JSONObject setup = object(Files.readAllBytes(marker.toPath()));
            if (setup.has("registry_journal")) {
                if (rawJournal == null) throw new IOException("Missing C.registry");
                setup.put("registry_journal", decode(rawJournal));
                writeJson(marker, setup);
            }
            JSONObject machine = new JSONObject();
            machine.put("id", id);
            machine.put("title", title);
            machine.put("language", language);
            machine.put("bytes", bytes);
            machine.put("created", (System.currentTimeMillis() - SWIFT_EPOCH_MS) / 1000.0);
            writeJson(new File(stage, "Machine.json"), machine);
        }
    }

    private static final class Library {
        final List<Map<String, Object>> decoded = new ArrayList<>();
        final List<Map<String, Object>> sorted = new ArrayList<>();

        double read(byte[] path, byte[] name, boolean elementalArts) {
            try {
                String folder = decode(name);
                File metadata = new File(decode(path));
                File drive = new File(metadata.getParentFile(), "C");
                if (!Files.isDirectory(drive.toPath(), LinkOption.NOFOLLOW_LINKS) ||
                    !Files.isRegularFile(metadata.toPath(), LinkOption.NOFOLLOW_LINKS) ||
                    !Files.isRegularFile(new File(drive, ".neo98-setup.json").toPath(),
                                         LinkOption.NOFOLLOW_LINKS)) return Double.NaN;
                JSONObject machine = object(Files.readAllBytes(metadata.toPath()));
                String id = string(machine, "id");
                UUID uuid = UUID.fromString(folder);
                if (!uuid.toString().equalsIgnoreCase(folder) ||
                    !uuid.toString().equalsIgnoreCase(id)) return Double.NaN;
                Object date = machine.get("created");
                if (!(date instanceof Number)) return Double.NaN;
                double created = ((Number) date).doubleValue();
                if (!Double.isFinite(created)) return Double.NaN;
                long bytes = integer(machine, "bytes");
                if (bytes < 0) return Double.NaN;
                Map<String, Object> item = new HashMap<>();
                item.put("id", folder);
                item.put("title", string(machine, "title"));
                item.put("language", string(machine, "language"));
                item.put("bytes", bytes);
                item.put("elementalArts", elementalArts);
                decoded.add(item);
                return created;
            } catch (Exception invalidMachine) {
                return Double.NaN;
            }
        }

        void emit(int index) {
            sorted.add(decoded.get(index));
        }
    }
}
