package sts1solver;

import com.google.gson.JsonObject;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

/** Verifies #194: backend instance tracking across unexpected restarts and route-continuation guards. */
public final class BackendRestartCheck {
    static void require(boolean condition, String message) {
        if (!condition) throw new AssertionError(message);
    }

    private static JsonObject request(long id, String op) {
        JsonObject request = new JsonObject();
        request.addProperty("id", id);
        request.addProperty("op", op);
        return request;
    }

    private static void rejectOldRoute(BackendClient client, long routeInstanceId) throws IOException {
        long before = client.instanceId();
        for (String op : Arrays.asList("advance", "choose", "cancel")) {
            require(!client.writeIfInstance(routeInstanceId, request(519, op)), op + " must reject stale routes");
            require(client.instanceId() == before, op + " must not launch a process");
        }
    }

    private static JsonObject waitReply(BackendClient client) throws InterruptedException {
        long deadline = System.currentTimeMillis() + 5000;
        while (System.currentTimeMillis() < deadline) {
            JsonObject reply = client.reply();
            if (reply != null) return reply;
            Thread.sleep(10);
        }
        throw new AssertionError("timed out waiting for backend probe reply");
    }

    private static void waitDead(BackendClient client) throws InterruptedException {
        long deadline = System.currentTimeMillis() + 5000;
        while (System.currentTimeMillis() < deadline) {
            if (!client.alive()) return;
            Thread.sleep(10);
        }
        throw new AssertionError("backend probe did not exit");
    }

    private static void waitExitCode(BackendClient client, int expected) throws InterruptedException {
        long deadline = System.currentTimeMillis() + 5000;
        while (System.currentTimeMillis() < deadline) {
            if (Integer.valueOf(expected).equals(client.lastExitCode())) return;
            Thread.sleep(10);
        }
        throw new AssertionError("expected exit code " + expected + ", got " + client.lastExitCode());
    }

    public static void main(String[] args) throws Exception {
        // 1. Route-continuation contract in SolverMod.
        require(SolverMod.requiresRouteInstance("advance"), "advance requires the solved backend instance");
        require(SolverMod.requiresRouteInstance("choose"), "choose requires the solved backend instance");
        require(!SolverMod.requiresRouteInstance("solve"), "solve may start a fresh backend instance");
        require(!SolverMod.requiresRouteInstance("cancel"), "cancel does not require starting a backend");

        // Idle state without an active route is unaffected by a dead or restarted backend.
        require(!SolverMod.routeInstanceLost(false, false, false, 0, false, 0), "idle before first solve");
        require(!SolverMod.routeInstanceLost(false, false, false, 1, false, 1), "idle after combat ended");
        require(!SolverMod.routeInstanceLost(false, false, false, 1, true, 2), "idle after backend restart");

        // Same live instance holds the route across busy, ready result, and awaitingAction.
        require(!SolverMod.routeInstanceLost(true, false, false, 1, true, 1), "in-flight solve on same instance");
        require(!SolverMod.routeInstanceLost(false, true, false, 1, true, 1), "ready route on same instance");
        require(!SolverMod.routeInstanceLost(false, false, true, 1, true, 1), "awaitingAction on same instance");

        // #194 Window A: backend dies while awaitingAction (e.g. after Vault play 3 before Turn 2 advance).
        require(SolverMod.routeInstanceLost(false, false, true, 1, false, 1),
            "dead backend during awaitingAction invalidates route");
        // Window B: backend dies while holding a ready result (Standby / branch picker).
        require(SolverMod.routeInstanceLost(false, true, false, 1, false, 1),
            "dead backend while holding result invalidates route");
        // Window C: backend died and another call (e.g. F6 export) already restarted it before advance/choose.
        require(SolverMod.routeInstanceLost(false, false, true, 1, true, 2),
            "restarted backend during awaitingAction invalidates route");
        require(SolverMod.routeInstanceLost(false, true, false, 1, true, 2),
            "restarted backend while holding result invalidates route");
        require(SolverMod.routeInstanceLost(true, false, false, 1, true, 2),
            "restarted backend during busy request invalidates route");
        require(SolverMod.routeInstanceLost(false, false, true, 0, true, 1),
            "active route with unbound instance id is rejected");

        // Messages distinguish exit vs restart in both languages.
        I18n.setLanguage("zh");
        require(SolverMod.backendLostMessage(false, 1, 1).contains("已退出"), "zh exit message");
        require(SolverMod.backendLostMessage(true, 1, 2).contains("已重启"), "zh restart message");
        I18n.setLanguage("en");
        require(SolverMod.backendLostMessage(false, 1, 1).contains("Backend exited"), "en exit message");
        require(SolverMod.backendLostMessage(true, 1, 2).contains("Backend restarted"), "en restart message");
        I18n.setLanguage("zh");

        // 2. Real subprocess lifecycle through BackendClient.
        Path temp = Files.createTempDirectory("solver-restart-check-");
        Path probe = temp.resolve("probe.py");
        Files.write(probe, Arrays.asList(
            "import json, sys",
            "for line in sys.stdin:",
            "    req = json.loads(line)",
            "    if req.get('op') == 'crash':",
            "        print(json.dumps({'status': 'debug_run_export', 'file': 'old'}), flush=True)",
            "        print(json.dumps({'id': req['id'], 'status': 'ready'}), flush=True)",
            "        sys.exit(req['code'])",
            "    print(json.dumps({'id': req.get('id', 0), 'status': 'ready', 'op': req.get('op')}), flush=True)"
        ), StandardCharsets.UTF_8);

        BackendClient client = new BackendClient(() -> {
            ProcessBuilder pb = new ProcessBuilder(args[0], "-u", probe.toString());
            pb.redirectErrorStream(false);
            return pb.start();
        });
        try {
            require(client.instanceId() == 0 && !client.alive(), "initial client has no instance");
            rejectOldRoute(client, 0);
            long routeInstanceId = client.startAndWrite(request(520, "solve"));
            require(routeInstanceId == 1 && client.alive(), "first solve starts and binds instance 1");
            client.start();
            require(client.instanceId() == routeInstanceId, "start on live process keeps instance id");
            require(waitReply(client).get("id").getAsLong() == 520, "first instance answered solve");

            // Leave both kinds of replies unread. Waiting for the reader to record exit ensures both were queued.
            JsonObject crashReq = request(521, "crash");
            crashReq.addProperty("code", 7);
            client.write(crashReq);
            waitDead(client);
            waitExitCode(client, 7);
            rejectOldRoute(client, routeInstanceId);
            require(SolverMod.routeInstanceLost(false, false, true, routeInstanceId, client.alive(), client.instanceId()),
                "Mod detects dead process before sending advance");

            // Simulate another caller restarting the backend before advance runs.
            client.start();
            long secondInstance = client.instanceId();
            require(secondInstance == 2 && client.alive(), "restart increments instance id");
            require(SolverMod.routeInstanceLost(false, false, true, routeInstanceId, client.alive(), client.instanceId()),
                "Mod still detects changed instance after restart");

            require(client.reply() == null && client.debugReply() == null, "restart isolates both reply queues");
            rejectOldRoute(client, routeInstanceId);
            rejectOldRoute(client, 0);

            // No stale request should have reached the new process before its first solve.
            routeInstanceId = client.startAndWrite(request(522, "solve"));
            require(routeInstanceId == secondInstance, "solve binds the instance that received it");
            require(waitReply(client).get("id").getAsLong() == 522, "restarted instance answers fresh solve first");
            require(!SolverMod.routeInstanceLost(false, true, false, routeInstanceId, client.alive(), client.instanceId()),
                "fresh solve rebinds route to instance 2");
            require(client.writeIfInstance(routeInstanceId, request(523, "advance")), "same instance accepts advance");
            require(waitReply(client).get("id").getAsLong() == 523, "same instance receives advance");

            crashReq.addProperty("code", 9);
            client.write(crashReq);
            waitDead(client);
            waitExitCode(client, 9);
        } finally {
            client.close();
            try { Files.deleteIfExists(probe); Files.deleteIfExists(temp); } catch (IOException ignored) { }
        }
        System.out.println("PASS: backend instance tracking, exit capture, reply isolation and guarded writes (#194)");
    }
}
