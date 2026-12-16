import {sack} from "sack.vfs"

console.log( "a:", sack.Network.ICMP.ping( (obj)=>{console.log( "result:", obj ) }, process.argv[2] || "www.google.com", 0, 10 ) );
