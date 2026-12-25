package sts1solver;

import com.google.gson.Gson;
import com.google.gson.JsonObject;
import com.google.gson.JsonParser;
import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Properties;
import java.util.concurrent.ConcurrentLinkedQueue;
import java.util.concurrent.TimeUnit;

/**
 * The backend process and its one-JSON-object-per-line pipe. A reader thread queues replies; the game thread
 * polls them. Requests and their bookkeeping belong to the caller.
 */
final class BackendClient {
    @FunctionalInterface
    interface ProcessLauncher {
        Process launch() throws IOException;
    }

    private final Gson gson = new Gson();
    private final ProcessLauncher launcher;
    private ConcurrentLinkedQueue<JsonObject> replies = new ConcurrentLinkedQueue<>();
    private ConcurrentLinkedQueue<JsonObject> debugReplies = new ConcurrentLinkedQueue<>();
    private volatile Process process;
    private BufferedWriter writer;
    private volatile long instanceId;
    private volatile Integer lastExitCode;
    private long lastExitedInstance;
    private volatile boolean closing;
    private volatile boolean runLog = true;

    BackendClient() {
        this(BackendClient::launchConfigured);
    }

    BackendClient(ProcessLauncher launcher) {
        this.launcher = launcher;
    }

    private static Process launchConfigured() throws IOException {
        Properties properties = new Properties();
        try (InputStream stream = BackendClient.class.getResourceAsStream("/solver.properties")) {
            if (stream == null) throw new IOException(I18n.t("缺少求解器路径配置，请重新安装。"));
            properties.load(stream);
        }
        Path log = BackendRuntime.dataDirectory(properties).resolve("backend.log");
        Files.createDirectories(log.getParent());
        ProcessBuilder pb = BackendRuntime.process(properties);
        pb.environment().put("PYTHONUTF8", "1");
        pb.environment().put("PYTHONIOENCODING", "utf-8");
        pb.redirectError(ProcessBuilder.Redirect.appendTo(log.toFile()));
        return pb.start();
    }

    /** Starts the process unless it is running; a restarted backend gets the run-log setting again. */
    synchronized void start() throws IOException {
        if (closing) throw new IOException("Backend client closed");
        if (alive()) return;
        Process child = launcher.launch();
        // A delayed reader can only publish into its own instance's queues.
        final ConcurrentLinkedQueue<JsonObject> normal = new ConcurrentLinkedQueue<>();
        final ConcurrentLinkedQueue<JsonObject> debug = new ConcurrentLinkedQueue<>();
        replies = normal;
        debugReplies = debug;
        process = child;
        final long currentInstance = ++instanceId;
        writer = new BufferedWriter(new OutputStreamWriter(child.getOutputStream(), StandardCharsets.UTF_8));
        Thread reader = new Thread(() -> {
            try (BufferedReader input = new BufferedReader(new InputStreamReader(child.getInputStream(), StandardCharsets.UTF_8))) {
                String line;
                while ((line = input.readLine()) != null) {
                    JsonObject reply = new JsonParser().parse(line).getAsJsonObject();
                    if (process != child) break;
                    if (reply.has("status") && reply.get("status").getAsString().startsWith("debug_")) debug.add(reply);
                    else normal.add(reply);
                }
            } catch (Exception failure) {
                if (process == child && !closing) {
                    JsonObject reply = new JsonObject();
                    reply.addProperty("id", -1);
                    reply.addProperty("status", "transport_error");
                    reply.addProperty("message", I18n.t("后台连接中断：") + failure.getMessage());
                    normal.add(reply);
                }
            } finally {
                recordExit(child, currentInstance);
            }
        }, "sts1-solver-reader");
        reader.setDaemon(true);
        reader.start();
        if (!runLog) sendRunLog();
    }

    private void recordExit(Process child, long exitedInstance) {
        try {
            if (!child.isAlive() || child.waitFor(1, TimeUnit.SECONDS)) {
                int code = child.exitValue();
                synchronized (this) {
                    if (closing && exitedInstance == instanceId) return;
                    if (exitedInstance > lastExitedInstance) {
                        lastExitedInstance = exitedInstance;
                        lastExitCode = code;
                    }
                }
                System.err.println("[STS1Solver] Backend instance #" + exitedInstance + " exited (code=" + code + ")");
            }
        } catch (InterruptedException ignored) {
            Thread.currentThread().interrupt();
        } catch (IllegalThreadStateException ignored) { }
    }

    /** Bind a new route to the exact instance that received the solve request. */
    synchronized long startAndWrite(JsonObject request) throws IOException {
        start();
        write(request);
        return instanceId;
    }

    /** Never start or switch processes between the instance check and the write. */
    synchronized boolean writeIfInstance(long expected, JsonObject request) throws IOException {
        if (expected == 0 || expected != instanceId || !alive()) return false;
        write(request);
        return true;
    }

    /** Writes to the current process without starting one; call start() first when a reply is needed. */
    synchronized void write(JsonObject request) throws IOException {
        if (writer == null) throw new IOException("Backend writer unavailable");
        writer.write(gson.toJson(request));
        writer.newLine();
        writer.flush();
    }

    synchronized boolean started() { return writer != null; }
    boolean alive() { return !closing && process != null && process.isAlive(); }
    /** Monotonic counter incremented each time a new backend process is launched (0 before first start). */
    long instanceId() { return instanceId; }
    Integer lastExitCode() { return lastExitCode; }
    synchronized JsonObject reply() { return replies.poll(); }
    /** Replies to export requests, which carry no request id. */
    synchronized JsonObject debugReply() { return debugReplies.poll(); }

    boolean runLog() { return runLog; }

    void setRunLog(boolean enabled) {
        runLog = enabled;
        sendRunLog();
    }

    private synchronized void sendRunLog() {
        if (writer == null) return;
        try {
            JsonObject request = new JsonObject();
            request.addProperty("op", "run_log");
            request.addProperty("enabled", runLog);
            write(request);
        } catch (IOException failure) { System.err.println("[STS1Solver] " + failure); }
    }

    /** EOF lets the supervisor terminate and reap its native worker. */
    synchronized void close() {
        closing = true;
        try { if (writer != null) writer.close(); } catch (IOException ignored) { }
        writer = null;
    }
}
