package org.camrelay

import android.content.ContentProvider
import android.content.ContentValues
import android.database.Cursor
import android.database.MatrixCursor
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.OpenableColumns
import java.io.File
import java.io.FileNotFoundException

/** Read-only URI grant for the single verified APK; no arbitrary file paths. */
class UpdateFileProvider:ContentProvider(){
    override fun onCreate()=true
    private fun file(uri:Uri):File{
        val ctx=context?:throw FileNotFoundException("No context")
        if(uri.authority!=ctx.packageName+".updates"||uri.path!="/update.apk")throw FileNotFoundException("Invalid update URI")
        val f=File(ctx.cacheDir,"camrelay-updates/update.apk")
        if(!f.isFile)throw FileNotFoundException("No verified update")
        return f
    }
    override fun getType(uri:Uri):String{file(uri);return "application/vnd.android.package-archive"}
    override fun openFile(uri:Uri,mode:String):ParcelFileDescriptor{
        if(mode!="r")throw FileNotFoundException("Read-only update")
        return ParcelFileDescriptor.open(file(uri),ParcelFileDescriptor.MODE_READ_ONLY)
    }
    override fun query(uri:Uri,projection:Array<out String>?,selection:String?,selectionArgs:Array<out String>?,sortOrder:String?):Cursor {
        val f=file(uri)
        val columns=projection?.map{it}?.toTypedArray()?:arrayOf(OpenableColumns.DISPLAY_NAME,OpenableColumns.SIZE)
        val cursor=MatrixCursor(columns)
        cursor.addRow(columns.map{when(it){OpenableColumns.DISPLAY_NAME->"CamRelay-update.apk";OpenableColumns.SIZE->f.length();else->null}}.toTypedArray())
        return cursor
    }
    override fun insert(uri:Uri,values:ContentValues?):Uri?=throw UnsupportedOperationException()
    override fun delete(uri:Uri,selection:String?,selectionArgs:Array<out String>?):Int=throw UnsupportedOperationException()
    override fun update(uri:Uri,values:ContentValues?,selection:String?,selectionArgs:Array<out String>?):Int=throw UnsupportedOperationException()
}
