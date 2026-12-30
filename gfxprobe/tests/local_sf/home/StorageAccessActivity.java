package io.androidcontainer.home;

import android.app.Activity;
import android.content.Intent;
import android.graphics.Color;
import android.net.Uri;
import android.os.Bundle;
import android.os.IBinder;
import android.os.Parcel;
import android.provider.Settings;
import android.util.Log;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.Switch;
import android.widget.TextView;
import android.widget.Toast;

/** Guest-only permission UI; changes the real guest AppOps after an explicit tap. */
public final class StorageAccessActivity extends Activity {
    private static final String SERVICE = "container.storage_access";
    private static final String DESCRIPTOR = "io.androidcontainer.IStorageAccess";
    private String target;
    private TextView heading, status;
    private Switch access;
    private boolean updating;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        Intent intent = getIntent();
        Uri uri = intent.getData();
        if (!Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION.equals(intent.getAction()) ||
                uri == null || !"package".equals(uri.getScheme()) || !uri.isOpaque()) {
            Log.e("ContainerStorage", "Invalid all files access intent");
            finish(); return;
        }
        target = uri.getSchemeSpecificPart();
        LinearLayout page = new LinearLayout(this);
        page.setOrientation(LinearLayout.VERTICAL);
        page.setPadding(24, 48, 24, 24);
        page.setBackgroundColor(Color.rgb(16, 27, 43));
        heading = text(page, "All files access", 26);
        text(page, target, 15);
        text(page, "Allow this app to manage shared files in this Android container.", 18);
        access = new Switch(this);
        access.setText("Allow access to shared files");
        access.setTextColor(Color.WHITE);
        access.setTextSize(18);
        page.addView(access, new LinearLayout.LayoutParams(-1, 96));
        status = text(page, "Checking access…", 16);
        Button done = new Button(this);
        done.setText("Done");
        done.setOnClickListener(view -> finish());
        page.addView(done);
        setContentView(page);
        access.setOnCheckedChangeListener((button, checked) -> {
            if (!updating) refresh(checked ? 1 : 0);
        });
    }

    private TextView text(LinearLayout page, String value, int size) {
        TextView view = new TextView(this);
        view.setText(value); view.setTextSize(size); view.setTextColor(Color.WHITE);
        view.setPadding(0, 12, 0, 12); page.addView(view); return view;
    }

    @Override protected void onResume() {
        super.onResume();
        if (target != null && access != null) refresh(-1);
    }

    private void refresh(int choice) {
        updating = true;
        Parcel data = Parcel.obtain(), reply = Parcel.obtain();
        try {
            IBinder service = (IBinder) Class.forName("android.os.ServiceManager")
                    .getMethod("getService", String.class).invoke(null, SERVICE);
            if (service == null) throw new IllegalStateException("Guest storage service unavailable");
            data.writeInterfaceToken(DESCRIPTOR);
            data.writeString(target);
            if (choice >= 0) data.writeInt(choice);
            if (!service.transact(IBinder.FIRST_CALL_TRANSACTION + (choice >= 0 ? 1 : 0), data, reply, 0))
                throw new IllegalStateException("Guest storage request unsupported");
            reply.readException();
            String label = reply.readString();
            int uid = reply.readInt(), mode = reply.readInt();
            boolean allowed = reply.readInt() != 0;
            if (reply.dataAvail() != 0) throw new IllegalStateException("Invalid guest storage reply");
            heading.setText("All files access\n" + label);
            access.setChecked(allowed); access.setEnabled(true);
            status.setText(allowed ? "Access allowed" : "Access not allowed");
            Log.i("ContainerStorage", "package=" + target + " uid=" + uid +
                    " mode=" + mode + " allowed=" + allowed + " changed=" + (choice >= 0));
        } catch (Exception e) {
            access.setEnabled(false);
            status.setText("Unable to update access. Close this page and try again.");
            Toast.makeText(this, "Unable to update file access", Toast.LENGTH_LONG).show();
            Log.e("ContainerStorage", "Storage access failed for " + target, e);
        } finally {
            data.recycle(); reply.recycle(); updating = false;
        }
    }
}
