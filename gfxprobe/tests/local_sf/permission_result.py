"""Permission bootstrap result, independent of the full SystemServer observation."""
import re
import xml.etree.ElementTree as ET


def permission_checkpoint(pid, guest, roles_xml, runtime_xml):
    """pid is supplied only after the live app-domain / Zygote-parent check."""
    checks = {
        'app_domain_child': pid is not None,
        'service_started': bool(pid and re.search(
            rf'ActivityManager: Start proc {re.escape(pid)}:com[.]android[.]permissioncontroller/u0a[0-9]+ for service ', guest)),
        'phase_550': 'SystemServerTiming: OnBootPhase_550 took to complete:' in guest,
        'phase_600': 'SystemServerTiming: OnBootPhase_600 took to complete:' in guest,
        'permissions_updated': 'PermissionControllerServiceImpl: Updating user sensitive for user 0' in guest,
        'no_permission_failure': not any(error in guest for error in (
            'Error granting/upgrading runtime permissions',
            'Only the system process can call grantDefaultRoles()',
        )),
        'shell_role_persisted': False,
        'runtime_permissions_persisted': False,
    }
    try:
        roles = ET.fromstring(roles_xml)
        checks['shell_role_persisted'] = roles.tag == 'roles' and any(
            role.get('name') == 'android.app.role.SYSTEM_SHELL' and
            any(holder.get('name') == 'com.android.shell' for holder in role.findall('holder'))
            for role in roles.findall('role'))
    except ET.ParseError:
        pass
    try:
        runtime = ET.fromstring(runtime_xml)
        granted = {
            permission.get('name')
            for package in runtime.findall('package')
            if package.get('name') == 'com.android.permissioncontroller'
            for permission in package.findall('permission')
            if permission.get('granted') == 'true'
        }
        checks['runtime_permissions_persisted'] = (
            runtime.tag == 'runtime-permissions' and runtime.get('version') == '9' and
            {'android.permission.MANAGE_ROLE_HOLDERS',
             'android.permission.GRANT_RUNTIME_PERMISSIONS'} <= granted)
    except ET.ParseError:
        pass
    return checks
