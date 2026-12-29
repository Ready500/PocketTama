// SPDX-License-Identifier: GPL-3.0-or-later
package org.ready500.pockettama;
import org.qtproject.qt.android.bindings.QtActivity;
import com.chaquo.python.Python;
import com.chaquo.python.android.AndroidPlatform;
import android.app.*;
import android.content.*;
import android.os.*;
import android.view.WindowManager;
import android.widget.Toast;
import android.net.Uri;
import java.io.*;
import java.util.concurrent.*;
import java.util.zip.*;
import java.util.*;
import java.security.MessageDigest;

public class Host extends QtActivity {
    static volatile Host activity;
    static final ExecutorService engine=Executors.newSingleThreadExecutor();
    static final ExecutorService files=Executors.newSingleThreadExecutor();
    static final java.util.concurrent.atomic.AtomicReference<String> selection=new java.util.concurrent.atomic.AtomicReference<>("");
    static volatile int mode;
    String task;
    static boolean asked, wantsCalls;
    static volatile Context context;
    private static native void displayChanged();
    private final BroadcastReceiver displayReceiver=new BroadcastReceiver(){
        @Override public void onReceive(Context c,Intent intent){
            try{displayChanged();}catch(UnsatisfiedLinkError loading){/* Qt still starting */}
        }
    };
    public static boolean interactive(){
        Context c=context;
        return c==null || c.getSystemService(PowerManager.class).isInteractive();
    }
    public static void minimize(){
        Host a=activity;
        if(a!=null)a.runOnUiThread(()->a.moveTaskToBack(true));
    }
    private void requestCalls(){
        if(Build.VERSION.SDK_INT>=33 && wantsCalls && !asked && hasWindowFocus()
            && checkSelfPermission("android.permission.POST_NOTIFICATIONS")!=0){
            asked=true;requestPermissions(new String[]{"android.permission.POST_NOTIFICATIONS"},624);
        }
    }
    @Override public void onWindowFocusChanged(boolean focus){
        super.onWindowFocusChanged(focus);
        if(focus)requestCalls();
    }
    @Override public void onCreate(Bundle b){
        context=getApplicationContext();
        activity=this;
        super.onCreate(b);
        IntentFilter filter=new IntentFilter(Intent.ACTION_SCREEN_OFF);
        filter.addAction(Intent.ACTION_SCREEN_ON);
        registerReceiver(displayReceiver,filter);
        NotificationManager nm=getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel("pets","Care calls",NotificationManager.IMPORTANCE_HIGH));
        nm.createNotificationChannel(new NotificationChannel("running","Background emulation",NotificationManager.IMPORTANCE_LOW));
    }
    @Override public void onDestroy(){
        unregisterReceiver(displayReceiver);
        if(activity==this){
            activity=null;
            if(isFinishing() && !isChangingConfigurations()){
                mode=0;stopService(new Intent(this,Keeper.class));
            }
        }
        super.onDestroy();
    }
    static void alert(String text){
        Host a=activity;
        if(a!=null)a.runOnUiThread(()->Toast.makeText(a,text,Toast.LENGTH_LONG).show());
    }
    public static boolean launch(int fd,String args){
        Context a=context;if(a==null)return false;
        engine.execute(()->{
            boolean transferred=false;
            try{
                if(!Python.isStarted())Python.start(new AndroidPlatform(a.getApplicationContext()));
                com.chaquo.python.PyObject module=Python.getInstance().getModule("pix_worker");
                transferred=true;
                int rc=module.callAttr("run",fd,args,
                    a.getApplicationInfo().nativeLibraryDir+"/libpix.so").toInt();
                if(rc!=0)alert("Pix stopped ("+rc+")");
            }catch(Throwable e){android.util.Log.e("PocketTama","Pix",e);alert(e.toString());}
            finally{if(!transferred)try{ParcelFileDescriptor.adoptFd(fd).close();}catch(IOException ignored){}}
        });
        return true;
    }
    static PendingIntent reopen(Context a){
        return PendingIntent.getActivity(a,0,new Intent(a,Host.class).addFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
            PendingIntent.FLAG_IMMUTABLE|PendingIntent.FLAG_UPDATE_CURRENT);
    }
    public static void notifyPet(String name,String text){
        Context a=context;if(a==null)return;
        if(Build.VERSION.SDK_INT>=33 && a.checkSelfPermission("android.permission.POST_NOTIFICATIONS")!=0)return;
        Notification n=new Notification.Builder(a,"pets").setContentTitle(name).setContentText(text)
            .setSmallIcon(android.R.drawable.ic_dialog_info).setContentIntent(reopen(a)).setAutoCancel(true).build();
        try{a.getSystemService(NotificationManager.class).notify(UUID.randomUUID().toString(),2,n);}
        catch(SecurityException ignored){/* User revoked permission during delivery. */}
    }
    public static void options(int wanted,boolean screen,boolean notify){
        Host a=activity;if(a==null)return;
        a.runOnUiThread(()->{
            if(screen)a.getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            else a.getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            if(mode!=wanted || (wanted!=0 && Keeper.instance==null)){
                int old=mode;mode=wanted;
                Intent i=new Intent(a,Keeper.class);
                try{
                    if(mode==0)a.stopService(i);
                    else if(old==0 || Keeper.instance==null)a.startForegroundService(i);
                    else Keeper.refresh();
                }catch(RuntimeException e){mode=0;alert("Android blocked background emulation.");}
            }
            if(!notify)asked=false;
            wantsCalls=notify;
            a.requestCalls();
        });
    }
    public static class Pulse extends BroadcastReceiver {
        @Override public void onReceive(Context c,Intent intent) {
            if(mode!=1||Keeper.instance==null)return;
            PowerManager.WakeLock wake=c.getSystemService(PowerManager.class)
                .newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,"PocketTama:alarm");
            wake.acquire(5000);
            if(Python.isStarted())new Thread(()->{
                try{Python.getInstance().getModule("pix_worker").callAttr("pulse");}
                catch(Exception e){android.util.Log.w("PocketTama","alarm",e);}
            },"Pix alarm").start();
            Keeper.refresh();
        }
    }
    public static class Keeper extends Service{
        static volatile Keeper instance;
        PowerManager.WakeLock lock;
        public IBinder onBind(Intent i){return null;}
        @Override public void onCreate(){
            super.onCreate();context=getApplicationContext();instance=this;
            lock=getSystemService(PowerManager.class).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK,"PocketTama:clock");
            lock.setReferenceCounted(false);
            startForeground(1,new Notification.Builder(this,"running").setContentTitle("PocketTama")
                .setContentText("Background emulation · tap to open").setContentIntent(reopen(this))
                .setSmallIcon(android.R.drawable.ic_media_play).setOngoing(true).build());
            refresh();
        }
        static void refresh(){
            Keeper k=instance;if(k==null)return;
            AlarmManager alarms=k.getSystemService(AlarmManager.class);
            PendingIntent beat=PendingIntent.getBroadcast(k,17,new Intent(k,Pulse.class),PendingIntent.FLAG_IMMUTABLE);
            if(mode==1)alarms.setAndAllowWhileIdle(AlarmManager.ELAPSED_REALTIME_WAKEUP,
                SystemClock.elapsedRealtime()+60000L,beat);
            else alarms.cancel(beat);
            if(mode==2&&!k.lock.isHeld())k.lock.acquire();
            if(mode!=2&&k.lock.isHeld())k.lock.release();
        }
        @Override public int onStartCommand(Intent i,int flags,int id){
            if(mode==0){
                // A cold service restart has no Qt engine. Never launch a second core.
                if(i==null)notifyPet("PocketTama","Open PocketTama to resume your saved session.");
                stopSelfResult(id);
                return START_NOT_STICKY;
            }
            refresh();
            return START_STICKY;
        }
        @Override public void onDestroy(){
            getSystemService(AlarmManager.class).cancel(PendingIntent.getBroadcast(this,17,
                new Intent(this,Pulse.class),PendingIntent.FLAG_IMMUTABLE));
            if(lock!=null&&lock.isHeld())lock.release();
            instance=null;super.onDestroy();
        }
    }
    public static void pick(String purpose){
        Host a=activity;if(a==null)return;
        a.runOnUiThread(()->{
            a.task=purpose;
            boolean save=purpose.equals("export");
            Intent i=new Intent(save?Intent.ACTION_CREATE_DOCUMENT:Intent.ACTION_OPEN_DOCUMENT);
            i.addCategory(Intent.CATEGORY_OPENABLE).setType(save?"application/octet-stream":"*/*");
            if(save)i.putExtra(Intent.EXTRA_TITLE,"PocketTama.tamasave");
            try{a.startActivityForResult(i,625);}catch(Exception e){selection.set("-");alert(e.toString());}
        });
    }
    public static String take(){return selection.getAndSet("");}
    @Override public void onActivityResult(int request,int result,Intent data){
        if(request!=625){super.onActivityResult(request,result,data);return;}
        if(result!=RESULT_OK||data==null||data.getData()==null){selection.set("-");return;}
        Uri uri=data.getData();
        if(!"content".equals(uri.getScheme())){selection.set("-");return;}
        if("export".equals(task)){selection.set(uri.toString());return;}
        String purpose=task;
        files.execute(()->{
            try{importDocument(uri,purpose);}
            catch(Exception e){selection.set("-");alert(e.toString());}
        });
    }
    void importDocument(Uri uri,String purpose) throws Exception {
        File tmp=File.createTempFile("import",".tmp",getCacheDir());
        try{
            MessageDigest hash=MessageDigest.getInstance("SHA-256");
            boolean zip;
            try(BufferedInputStream in=new BufferedInputStream(getContentResolver().openInputStream(uri));
                FileOutputStream out=new FileOutputStream(tmp)){
                in.mark(2);zip=in.read()=='P' && in.read()=='K';in.reset();
                byte[] buf=new byte[65536];int n;long total=0;
                while((n=in.read(buf))!=-1){
                    total+=n;if(total>128L*1024*1024)throw new IOException("File exceeds 128 MiB");
                    hash.update(buf,0,n);out.write(buf,0,n);
                }
            }
            if("pix".equals(purpose)){
                Map<String,String> models=new LinkedHashMap<>();
                if(zip){
                    try(ZipFile archive=new ZipFile(tmp)){
                        Enumeration<? extends ZipEntry> list=archive.entries();
                        int count=0;
                        while(list.hasMoreElements()){
                            ZipEntry e=list.nextElement();
                            if(e.getSize()!=8388608)continue;
                            if(++count>12)throw new IOException("Too many firmware files");
                            try(InputStream in=archive.getInputStream(e)){pix(in,models);}
                        }
                    }
                }else if(tmp.length()==8388608)try(InputStream in=new FileInputStream(tmp)){pix(in,models);}
                if(models.isEmpty())throw new IOException("No supported Pix firmware found");
                if(models.size()==1){selection.set(models.values().iterator().next());return;}
                String[] names=models.keySet().toArray(new String[0]);
                runOnUiThread(()->new AlertDialog.Builder(this).setTitle("Choose a Pix")
                    .setItems(names,(d,i)->selection.set(models.get(names[i]))).setOnCancelListener(d->selection.set("-")).show());
            }else{
                File dest=new File(getFilesDir(),hex(hash.digest())+(zip?".zip":".bin"));
                // Refresh even a previously cached import if its private copy was damaged.
                if(!tmp.renameTo(dest))throw new IOException("Cannot copy file");
                selection.set(dest.getAbsolutePath());
            }
        }finally{tmp.delete();}
    }
    static String hex(byte[] digest){
        StringBuilder out=new StringBuilder();for(byte b:digest)out.append(String.format(Locale.ROOT,"%02x",b&255));return out.toString();
    }
    void pix(InputStream in,Map<String,String> models)throws Exception{
        byte[] bytes=new byte[8388608];new DataInputStream(in).readFully(bytes);
        String id=hex(MessageDigest.getInstance("SHA-1").digest(bytes));
        String title;
        switch(id){
            case "bd5510a38cd4b293bc89bced99718d2998c5b893": title="Tamagotchi Pix";break;
            case "ecf0710840136e5087ee93b6ab22eac9f9da26a6": title="Pix Wave 2";break;
            case "4c56e84ee96d38ac858608aa75a082fa5109c895": title="Pix Party";break;
            default:return;
        }
        File dest=new File(getFilesDir(),id+".bin");
        File temp=File.createTempFile("pix",".tmp",getFilesDir());
        try(FileOutputStream out=new FileOutputStream(temp)){out.write(bytes);}
        if(!temp.renameTo(dest))throw new IOException("Cannot import Pix");
        models.put(title,dest.getAbsolutePath());
    }
}
