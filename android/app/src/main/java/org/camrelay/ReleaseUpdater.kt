package org.camrelay

import android.app.Activity
import android.content.ClipData
import android.content.Intent
import android.content.pm.PackageManager
import android.net.Uri
import android.provider.Settings
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.net.URL
import java.security.MessageDigest
import javax.net.ssl.HttpsURLConnection
import org.json.JSONArray

/** Public releases, including the numbered experimental releases. No token. */
internal object ReleaseUpdater {
    const val APK="CamRelay-Android-release.apk"
    const val SUMS="SHA256SUMS.txt"
    private const val BASE="https://github.com/Anshul-sys32/CamRelay/releases/"
    private const val LIMIT=512L*1024*1024
    data class Release(val tag:String,val size:Long)
    fun version(text:String):List<Int>? {
        val m=Regex("^v?([0-9]{1,6})\\.([0-9]{1,6})\\.([0-9]{1,6})$").matchEntire(text)?:return null
        return m.groupValues.drop(1).map{it.toInt()}
    }
    fun newer(a:String,b:String):Boolean {
        val av=version(a)?:return false;val bv=version(b)?:return false
        for(i in 0..2)if(av[i]!=bv[i])return av[i]>bv[i]
        return false
    }
    fun digest(text:String,name:String):String? {
        val matches=text.lineSequence().map{it.removeSuffix("\r")}.filter{
            it.length==66+name.length && it.substring(66)==name && (it.substring(64,66)=="  "||it.substring(64,66)==" *")
        }.map{it.take(64).lowercase()}.toList()
        return matches.singleOrNull()?.takeIf{it.matches(Regex("[0-9a-f]{64}"))}
    }
    private fun allowed(url:URL):Boolean {
        val host=url.host.lowercase()
        return url.protocol=="https"&&url.userInfo==null&&(url.port==-1||url.port==443)&&
            (host=="github.com"||host=="api.github.com"||host.endsWith(".githubusercontent.com"))
    }
    private fun <T> get(address:String,read:(InputStream)->T):T {
        var url=URL(address)
        repeat(6){
            if(!allowed(url))throw IOException("Untrusted update URL")
            val connection=url.openConnection() as HttpsURLConnection
            connection.instanceFollowRedirects=false
            connection.connectTimeout=15_000;connection.readTimeout=30_000
            connection.setRequestProperty("User-Agent","CamRelay-Android")
            try{
                val code=connection.responseCode
                if(code in listOf(301,302,303,307,308)){
                    val location=connection.getHeaderField("Location")?:throw IOException("Missing update redirect")
                    url=URL(url,location)
                }else{
                    if(code!=200)throw IOException("GitHub returned HTTP $code")
                    return connection.inputStream.use(read)
                }
            }finally{connection.disconnect()}
        }
        throw IOException("Too many update redirects")
    }
    private fun small(address:String,limit:Int):String=get(address){input->
        val out=ByteArrayOutputStream();val buffer=ByteArray(16*1024)
        val start=android.os.SystemClock.elapsedRealtime()
        while(true){
            if(android.os.SystemClock.elapsedRealtime()-start>60_000)throw IOException("Update request timed out")
            val n=input.read(buffer);if(n<0)break
            if(out.size()+n>limit)throw IOException("Update response too large")
            out.write(buffer,0,n)
        }
        out.toString(Charsets.UTF_8.name())
    }
    fun check(current:String):Release? {
        require(version(current)!=null){"Invalid installed version"}
        val releases=JSONArray(small("https://api.github.com/repos/Anshul-sys32/CamRelay/releases?per_page=50",2*1024*1024))
        var best:Release?=null
        for(i in 0 until releases.length()){
            val release=releases.getJSONObject(i)
            val tag=release.optString("tag_name")
            if(release.optBoolean("draft")||!tag.startsWith("v")||!newer(tag,best?.tag?:current))continue
            val assets=release.optJSONArray("assets")?:continue
            var size=0L;var checksum=false
            for(j in 0 until assets.length()){
                val asset=assets.getJSONObject(j)
                when(asset.optString("name")){APK->size=asset.optLong("size");SUMS->checksum=true}
            }
            if(checksum&&size in 1..LIMIT)best=Release(tag,size)
        }
        return best
    }
    fun cache(activity:Activity)=File(activity.cacheDir,"camrelay-updates")
    fun apk(activity:Activity)=File(cache(activity),"update.apk")
    @Suppress("DEPRECATION")
    fun verifyPackage(activity:Activity,file:File){
        val manager=activity.packageManager
        val installed=manager.getPackageInfo(activity.packageName,PackageManager.GET_SIGNING_CERTIFICATES)
        val incoming=manager.getPackageArchiveInfo(file.absolutePath,PackageManager.GET_SIGNING_CERTIFICATES)
            ?:throw IOException("Downloaded APK is invalid")
        if(incoming.packageName!=activity.packageName||incoming.longVersionCode<=installed.longVersionCode)
            throw IOException("APK package or version is invalid")
        val existing=installed.signingInfo?.apkContentsSigners?.toSet()
        val candidate=incoming.signingInfo?.apkContentsSigners?.toSet()
        if(existing.isNullOrEmpty()||candidate.isNullOrEmpty()||existing!=candidate)
            throw IOException("APK signing key differs from this installation. Android cannot install it as an update. A consistently signed release is required.")
    }
    @Synchronized fun download(activity:Activity,release:Release,progress:(Int)->Unit):File {
        require(version(release.tag)!=null&&release.tag.startsWith("v")&&release.size in 1..LIMIT)
        val expected=digest(small(BASE+"download/"+release.tag+"/"+SUMS,128*1024),APK)
            ?:throw IOException("Missing or invalid APK SHA-256")
        val dir=cache(activity)
        if(!dir.exists()&&!dir.mkdirs())throw IOException("Cannot create update cache")
        val temporary=File(dir,"update.part.apk");val result=apk(activity)
        temporary.delete()
        try{
            val hash=MessageDigest.getInstance("SHA-256")
            var count=0L;var last=-1
            get(BASE+"download/"+release.tag+"/"+APK){input->
                FileOutputStream(temporary).use{out->
                    val buffer=ByteArray(64*1024);val started=android.os.SystemClock.elapsedRealtime()
                    while(true){
                        if(android.os.SystemClock.elapsedRealtime()-started>10*60*1000)throw IOException("Update download timed out")
                        val n=input.read(buffer);if(n<0)break
                        count+=n;if(count>release.size)throw IOException("APK larger than release metadata")
                        out.write(buffer,0,n);hash.update(buffer,0,n)
                        val percent=(count*100/release.size).toInt()
                        if(percent!=last){last=percent;progress(percent)}
                    }
                    out.fd.sync()
                }
            }
            val actual=hash.digest().joinToString(""){"%02x".format(it.toInt() and 255)}
            if(count!=release.size||actual!=expected)throw IOException("APK checksum verification failed")
            verifyPackage(activity,temporary)
            if(result.exists()&&!result.delete())throw IOException("Cannot replace cached update")
            if(!temporary.renameTo(result))throw IOException("Cannot finalize verified APK")
            return result
        }finally{temporary.delete()}
    }
    fun install(activity:Activity):Boolean {
        val file=apk(activity);if(!file.isFile)throw IOException("Download the update again")
        verifyPackage(activity,file)
        if(!activity.packageManager.canRequestPackageInstalls()){
            activity.startActivity(Intent(Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES,Uri.parse("package:"+activity.packageName)))
            return false
        }
        val uri=Uri.parse("content://"+activity.packageName+".updates/update.apk")
        val intent=Intent(Intent.ACTION_VIEW).setDataAndType(uri,"application/vnd.android.package-archive")
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        intent.clipData=ClipData.newRawUri("CamRelay verified update",uri)
        activity.startActivity(intent)
        return true
    }
    @Suppress("DEPRECATION")
    fun cleanup(activity:Activity){
        val f=apk(activity)
        if(f.isFile){
            val archived=activity.packageManager.getPackageArchiveInfo(f.absolutePath,0)
            val installed=activity.packageManager.getPackageInfo(activity.packageName,0)
            if(archived==null||archived.packageName!=activity.packageName||archived.longVersionCode<=installed.longVersionCode)f.delete()
        }
    }
}
