package org.camrelay
import org.junit.Assert.*
import org.junit.Test
class AnnexBTest {
    @Test fun convertLengthPrefixed(){
        val source=byteArrayOf(0,0,0,2,0x67,0,0,0,0,2,0x68,0)
        val bytes=AnnexB.normalize(source)
        assertEquals(setOf(7,8),AnnexB.types(bytes))
        assertArrayEquals(bytes,AnnexB.normalize(bytes))
    }
    @Test(expected=java.io.IOException::class) fun rejectTruncated(){AnnexB.normalize(byteArrayOf(0,0,0,9,0x65))}
}
