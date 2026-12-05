package org.ragtime.radio

import android.content.Context
import android.net.nsd.NsdManager
import android.net.nsd.NsdServiceInfo
import android.os.Handler
import android.os.Looper

/** A desktop Ragtime found on the LAN: what it calls itself, and where. */
internal data class FoundDesk(val name:String,val host:String,val port:Int)

/**
 * Desktop Ragtimes on the LAN that let phones sit at them, found by mDNS
 * (_ragtime._tcp, which SeatServer answers for) through Android's own
 * NsdManager. Found ones are resolved one at a time, as NsdManager wants,
 * and handed over on the main thread.
 */
internal class DeskFinder(context:Context,private val found:(List<FoundDesk>)->Unit) {
    private val nsd=context.getSystemService(NsdManager::class.java)
    private val main=Handler(Looper.getMainLooper())
    private val desks=LinkedHashMap<String,FoundDesk>()
    private val waiting=ArrayDeque<NsdServiceInfo>()
    private var resolving=false
    private var listener:NsdManager.DiscoveryListener?=null

    fun start() {
        if(listener!=null||nsd==null)return
        val l=object:NsdManager.DiscoveryListener {
            override fun onDiscoveryStarted(serviceType:String) {}
            override fun onDiscoveryStopped(serviceType:String) {}
            override fun onStartDiscoveryFailed(serviceType:String,errorCode:Int) { main.post { listener=null } }
            override fun onStopDiscoveryFailed(serviceType:String,errorCode:Int) {}
            override fun onServiceFound(info:NsdServiceInfo) { main.post { waiting.addLast(info);next() } }
            override fun onServiceLost(info:NsdServiceInfo) { main.post { if(desks.remove(info.serviceName)!=null)found(desks.values.toList()) } }
        }
        listener=l
        runCatching { nsd.discoverServices(SeatWire.SERVICE,NsdManager.PROTOCOL_DNS_SD,l) }.onFailure { listener=null }
    }
    fun stop() {
        val l=listener ?: return
        listener=null
        runCatching { nsd?.stopServiceDiscovery(l) }
        waiting.clear()
    }
    @Suppress("DEPRECATION") // resolveService: its replacement needs Android 14
    private fun next() {
        if(resolving||listener==null)return
        val info=waiting.removeFirstOrNull() ?: return
        resolving=true
        val done=object:NsdManager.ResolveListener {
            override fun onResolveFailed(info:NsdServiceInfo,errorCode:Int) { main.post { resolving=false;next() } }
            override fun onServiceResolved(info:NsdServiceInfo) {
                val host=info.host?.hostAddress ?: ""
                main.post {
                    resolving=false
                    if(host.isNotEmpty()&&!host.contains(':')) { desks[info.serviceName]=FoundDesk(info.serviceName,host,info.port);found(desks.values.toList()) }
                    next()
                }
            }
        }
        runCatching { nsd?.resolveService(info,done) }.onFailure { resolving=false }
    }
}
