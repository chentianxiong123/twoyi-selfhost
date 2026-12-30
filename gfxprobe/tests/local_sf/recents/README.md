# Guest recent tasks

This is our own small task UI, not TwoyiLauncher or a copied launcher engine.
The guest framework resource fixes its recents component to
`com.android.launcher3/com.android.quickstep.RecentsActivity`; this APK supplies
that compatibility identity and an independent implementation. The HOME remains
`io.androidcontainer.home`. The APK is installed only in the container's private
system tree, under the host application's `/data`.

SystemUI's real three-button navigation binds the Quickstep service. Its forward
Binder contract is the Apache-2.0 AOSP interface from
[`android-13.0.0_r74`](https://github.com/aosp-mirror/platform_frameworks_base/blob/android-13.0.0_r74/packages/SystemUI/shared/src/com/android/systemui/shared/recents/IOverviewProxy.aidl).
Only unused imports were removed; transaction numbers and argument types are
unchanged. The SDK AIDL compiler generates the Java implementation during build.
The service requires STATUS_BAR_SERVICE and verifies the guest SystemUI UID on
every application transaction. No reverse SystemUI interface or navigation
surface is retained. Split screen, gesture navigation and assistant integration
are not implemented.

The framework recognizes the configured recents UID. Public ActivityManager
methods list real tasks and bring their existing Activity stacks forward; the
ordinary target-SDK hidden-API checks remain enabled. Manifest package queries
make launchable apps visible without QUERY_ALL_PACKAGES. Closing a task uses
the narrow `container.desktop_tasks` Binder service: only this preinstalled,
unshared guest package may request it, and SystemServer validates a currently
recent user-0/display-0 launchable application task before removing it. HOME,
SystemUI and recents tasks cannot be closed through this endpoint. This does
not establish isolation between Linux UIDs; the container still shares its
host application's Linux credentials.

The UI currently shows task labels and package names, without preview cards.
Task snapshots and transitions are handled separately by the real window
manager, SurfaceFlinger and the authenticated GPU bridge.
