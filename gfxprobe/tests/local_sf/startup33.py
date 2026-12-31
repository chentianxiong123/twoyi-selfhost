"""Adapt the pinned public QPR3 SystemServer, never the sample startup class.

Only complete, checked trace regions change. The public boot phases, core
service order and synthetic callback ABI stay together with their class family.
"""
import re

SERVER = 'Lcom/android/server/SystemServer;'
POLICY = 'Lio/androidcontainer/server/StartupPolicy;'
TRACE_END = re.compile(r'^    invoke-virtual(?:/range)? \{[^\n]+\}, '
                       r'Landroid/util/TimingsTraceLog;->traceEnd\(\)V\n', re.M)


def replace_region(method, start, end, body):
    """Reject a cut across a branch/exception edge before touching the DEX."""
    region = method[start:end]
    outside = method[:start] + method[end:]
    labels = set(re.findall(r'^\s*(:[\w]+)\s*$', region, re.M))
    escaped = labels & set(re.findall(r':[\w]+', outside))
    if escaped:
        raise RuntimeError('Startup region has incoming control flow: ' + str(sorted(escaped)))
    return method[:start] + body + method[end:]


def trace_start(method, name):
    matches = list(re.finditer(r'^    const-string(?:/jumbo)? (v\d+), "' +
                              re.escape(name) + r'"\n', method, re.M))
    if len(matches) != 1:
        raise RuntimeError('Unexpected public startup trace: ' + name)
    return matches[0]


def trace(method, name, body):
    start = trace_start(method, name).start()
    end = TRACE_END.search(method, start)
    if not end:
        raise RuntimeError('Unterminated public startup trace: ' + name)
    return replace_region(method, start, end.end(), body)


def publish(factory, service):
    # v0/v8 are temporary here; v1/v2/v7/v22 carry public callback captures.
    return f'''    invoke-static {{v13}}, Lio/androidcontainer/server/{factory};
    move-result-object v8
    const-string v0, "{service}"
    invoke-static {{v0, v8}}, Landroid/os/ServiceManager;->addService(Ljava/lang/String;Landroid/os/IBinder;)V
'''


def lifecycle(name, jar):
    return f'''    iget-object v0, v15, {SERVER}->mSystemServiceManager:Lcom/android/server/SystemServiceManager;
    const-string v7, "{name}"
    const-string v8, "/apex/{jar}"
    invoke-virtual {{v0, v7, v8}}, Lcom/android/server/SystemServiceManager;->startServiceFromJar(Ljava/lang/String;Ljava/lang/String;)Lcom/android/server/SystemService;
'''


# No hardware/audio/netd backend is selected for these public service lifecycles.
# Values moved by the original blocks remain live in the later AMS callback.
OMITTED = {
    'IpConnectivityMetrics': '',
    'NetworkWatchlistService': '',
    'StartVibratorManagerService': '',
    'StartCameraServiceProxy': '',
    'StartAudioService': '    move-object/from16 v16, v2\n    move-object/from16 v24, v3\n',
    'StartSoundTriggerMiddlewareService': '',
    'StartSoundTrigger': '',
    'StartVoiceRecognitionManager': '',
    'StartWiredAccessoryManager': '',
    'StartMediaSessionService': '',
    'StartMediaRouterService': '    const/4 v2, 0x0\n',
    'StartMediaCommunicationService': '',
    'StartMediaProjectionManager': '',
    'StartAdbService': '',
    'StartNetworkTimeUpdateService': '    const/4 v1, 0x0\n',
    'StartStatsPullAtomService': '',
}


def patch(source):
    if re.search(r'twoyi|shouldStartPeripheral', source, re.I):
        raise RuntimeError('Startup input must be the pinned public SystemServer')
    changed = []

    def method(name, transform):
        nonlocal source
        pattern = r'^([.]method [^\n]* ' + re.escape(name) + r'\([^\n]*\n)(.*?)^([.]end method)'
        def apply(match):
            changed.append(match[1].strip().removeprefix('.method '))
            return match[1] + transform(match[2]) + match[3]
        source, count = re.subn(pattern, apply, source, flags=re.M | re.S)
        if count != 1:
            raise RuntimeError('Unexpected public startup method: ' + name)

    def bootstrap(body):
        anchor = trace_start(body, 'StartWatchdog').start()
        return body[:anchor] + f'    invoke-static {{}}, {POLICY}->begin()V\n\n' + body[anchor:]

    def run(body):
        anchor = '    invoke-static {v5, p0, v0, v1}, Lcom/android/internal/util/FrameworkStatsLog;->write(IIJ)V\n'
        if body.count(anchor) != 1:
            raise RuntimeError('Unexpected public elapsed-time diagnostic')
        # The APK starts long after the host kernel booted. Use our own elapsed
        # interval only for the slow-start warning; preserve platform stats.
        return body.replace(anchor, anchor + f'    invoke-static {{v0, v1}}, {POLICY}->elapsedSinceStart(J)J\n'
                            '    move-result-wide v0\n')

    def other(body):
        # No guest NetworkStack/netd. Plain sockets use the host APK network.
        start = trace_start(body, 'InitConnectivityModuleConnector').start()
        end = trace_start(body, 'StartFontManagerService').start()
        management = publish('NetworkControl;->createManagement(Landroid/content/Context;)Landroid/os/IBinder',
                             'network_management')
        body = replace_region(body, start, end, management + '    const/4 v1, 0x0\n\n')
        start = trace_start(body, 'StartNetworkPolicyManagerService').start()
        end = trace_start(body, 'StartSystemUpdateManagerService').start()
        network = publish('PolicyControl;->create(Landroid/content/Context;)Landroid/os/IBinder', 'netpolicy')
        network += lifecycle('com.android.server.ConnectivityServiceInitializer',
                             'com.android.tethering/javalib/service-connectivity.jar')
        # Capability Binder is always available; no Wi-Fi hardware feature is added.
        network += lifecycle('com.android.server.wifi.WifiService',
                             'com.android.wifi/javalib/service-wifi.jar')
        network += publish('NetworkControl;->createVpn(Landroid/content/Context;)Landroid/os/IBinder',
                           'vpn_management')
        # The public ready callback takes concrete legacy service objects. Our
        # Binder backends are ready on publication, so these captures stay null.
        network += '''    const/4 v2, 0x0
    const/4 v7, 0x0
    const/4 v8, 0x0
    const/16 v22, 0x0
'''
        body = replace_region(body, start, end, network + '\n')
        for name, live in OMITTED.items():
            register = trace_start(body, name)[1]
            body = trace(body, name, f'    const-string {register}, "{name}"\n'
                         f'    invoke-static {{{register}}}, {POLICY}->unavailable(Ljava/lang/String;)V\n' + live)
        return body

    def ready(body):
        # Leave the public connectivity readiness callback and null-checked
        # platform callbacks intact. Never start an absent NetworkStack module.
        start = trace_start(body, 'StartNetworkStack').start()
        end = trace_start(body, 'MakeCountryDetectionServiceReady').start()
        return replace_region(body, start, end,
                              f'    invoke-static {{}}, {POLICY}->networkReady()V\n\n')

    method('run', run)
    method('startBootstrapServices', bootstrap)
    method('startOtherServices', other)
    method('lambda$startOtherServices$5', ready)
    return source, changed


def manager(source):
    # The still-unselected UserController calls this non-public diagnostic
    # method. Keep its one-argument ABI as our own elapsed-time adapter, without
    # the sample's hardware-name branch or its unused two-argument overload.
    if re.search(r'twoyi|getBootElapsedTimeForDiagnostics', source, re.I):
        raise RuntimeError('Lifecycle manager input must be public QPR3')
    return source + f'''
.method public getBootElapsedTimeForDiagnostics(J)J
    .locals 2
    invoke-static {{p1, p2}}, {POLICY}->elapsedSinceStart(J)J
    move-result-wide v0
    return-wide v0
.end method
'''
